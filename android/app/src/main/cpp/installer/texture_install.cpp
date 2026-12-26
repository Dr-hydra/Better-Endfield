#include "texture_install.h"
#include "texture_workers.h"
#include "astcenc.h"
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace betterendfieldnext {
using J=BetterEndfieldNext::CustomModel::BemJson;
namespace {
std::mutex activeMutex;
astcenc_context* activeContext=nullptr;
struct CompressionScope {
    explicit CompressionScope(astcenc_context* context) {
        std::lock_guard lock(activeMutex);
        activeContext=context;
    }
    ~CompressionScope() {
        std::lock_guard lock(activeMutex);
        activeContext=nullptr;
    }
};
void require(bool value,const char* message) {if(!value) throw std::runtime_error(message);}
void check(astcenc_error error) {if(error!=ASTCENC_SUCCESS) throw std::runtime_error(astcenc_get_error_string(error));}
size_t mipSize(int format,unsigned w,unsigned h) {
    switch(format) {
    case 4:return size_t(w)*h*4;
    case 63:return size_t(w)*h;
    case 10:case 26:return size_t((w+3)/4)*((h+3)/4)*8;
    case 12:case 25:case 27:return size_t((w+3)/4)*((h+3)/4)*16;
    case 48:case 49:case 50: {unsigned b=unsigned(format-44);return size_t((w+b-1)/b)*((h+b-1)/b)*16;}
    default:throw std::runtime_error("Unsupported source texture format");
    }
}
size_t chainSize(int format,unsigned w,unsigned h,unsigned levels) {
    size_t size=0;
    for(unsigned m=0;m<levels;++m) size+=mipSize(format,std::max(w>>m,1u),std::max(h>>m,1u));
    return size;
}

void decodeRows(const uint8_t* source,int format,unsigned w,unsigned h,uint8_t* pixels) {
    if(format==4) {std::memcpy(pixels,source,size_t(w)*h*4);return;}
    if(format==63) {
        for(size_t i=0;i<size_t(w)*h;++i) {
            pixels[i*4]=source[i];pixels[i*4+1]=pixels[i*4+2]=0;pixels[i*4+3]=255;
        }
        return;
    }
    unsigned step=(format==10||format==26)?8:16;
    for(unsigned y=0;y<h;y+=4) {
        for(unsigned x=0;x<w;x+=4,source+=step) {
            alignas(16) uint8_t block[64]{};
            switch(format) {
            case 10:bcdec_bc1(source,block,16);break;
            case 12:bcdec_bc3(source,block,16);break;
            case 25:require(source[0]!=0,"Invalid BC7 mode");bcdec_bc7(source,block,16);break;
            case 26:bcdec_bc4(source,block,4);break;
            case 27:bcdec_bc5(source,block,8);break;
            default:throw std::runtime_error("Cannot decode this source format");
            }
            for(unsigned by=0;by<4 && y+by<h;++by) for(unsigned bx=0;bx<4 && x+bx<w;++bx) {
                auto* p=pixels+(size_t(y+by)*w+x+bx)*4;unsigned i=by*4+bx;
                if(format==26) {p[0]=block[i];p[1]=p[2]=0;p[3]=255;}
                else if(format==27) {
                    float x_val = block[i*2] * (2.0f / 255.0f) - 1.0f;
                    float y_val = block[i*2+1] * (2.0f / 255.0f) - 1.0f;
                    float z_val = std::sqrt(std::max(0.0f, 1.0f - x_val*x_val - y_val*y_val));
                    p[0]=block[i*2];
                    p[1]=block[i*2+1];
                    p[2]=uint8_t(std::lround((z_val + 1.0f) * 127.5f));
                    p[3]=255;
                }
                else std::memcpy(p,block+i*4,4);
            }
        }
    }
}

enum class NormalMode { None, MissingZ, Reconstruct };

// Work in BC block rows aligned to the downsampling factor. Each task owns
// its output rows, including the final partial row of an odd-sized mip.
void decodeMip(TextureWorkers& workers,const uint8_t* source,int format,unsigned w,unsigned h,
    unsigned factor,NormalMode normal,uint8_t* output,const std::function<void()>& checkpoint) {
    const unsigned ow=std::max(w/factor,1u),oh=std::max(h/factor,1u);
    const unsigned alignment=std::max(factor,4u);
    const unsigned band=alignment*std::max(1u,16384u/(w*alignment));
    const unsigned bands=(h+band-1)/band;
    std::atomic<unsigned> next{0};
    workers.run(std::max(1u,bands/4),[&](unsigned) {
        std::vector<uint8_t> scratch;
        for(;;) {
            const unsigned y=next.fetch_add(band,std::memory_order_relaxed);
            if(y>=h || y/factor>=oh) break;
            checkpoint();
            const unsigned rows=std::min(band,h-y);
            const auto* input=source+mipSize(format,w,y);
            auto* dest=output+size_t(y/factor)*ow*4;
            const unsigned outRows=std::min(oh-y/factor,(rows+factor-1)/factor);
            if(factor==1) {
                decodeRows(input,format,w,rows,dest);
            } else {
                scratch.resize(size_t(w)*rows*4);
                decodeRows(input,format,w,rows,scratch.data());
                for(unsigned oy=0;oy<outRows;++oy) for(unsigned ox=0;ox<ow;++ox) {
                    unsigned sum[4]{},count=0;
                    for(unsigned sy=oy*factor;sy<std::min(rows,(oy+1)*factor);++sy) {
                        for(unsigned sx=ox*factor;sx<std::min(w,(ox+1)*factor);++sx) {
                            const auto* p=scratch.data()+(size_t(sy)*w+sx)*4;
                            for(unsigned c=0;c<4;++c) sum[c]+=p[c];
                            ++count;
                        }
                    }
                    auto* q=dest+(size_t(oy)*ow+ox)*4;
                    for(unsigned c=0;c<4;++c) q[c]=uint8_t((sum[c]+count/2)/count);
                }
            }
            // BC5 already reconstructs Z during decoding, before any scaling.
            if(normal==NormalMode::None || (format==27 && factor==1)) continue;
            for(size_t i=0;i<size_t(ow)*outRows*4;i+=4) {
                if(normal==NormalMode::MissingZ && dest[i+2]>5) continue;
                float x=dest[i]*(2.0f/255)-1,yValue=dest[i+1]*(2.0f/255)-1;
                dest[i+2]=uint8_t(std::lround((std::sqrt(std::max(0.0f,1-x*x-yValue*yValue))+1)*127.5f));
                dest[i+3]=255;
            }
        }
    });
}

using Progress = std::function<void(unsigned,unsigned,float)>;

struct AstcEncoder {
    std::unique_ptr<astcenc_context,decltype(&astcenc_context_free)> context{nullptr,astcenc_context_free};
    unsigned block=0,threads=1;

    AstcEncoder(TextureWorkers& workers,int target,unsigned w,unsigned h) {
        if(target==4) return; // RGBA32 is decoded directly into the result.
        block=target==50?6:4;
        astcenc_config config{};
        check(astcenc_config_init(block==6?ASTCENC_PRF_LDR_SRGB:ASTCENC_PRF_LDR,
            block,block,1,ASTCENC_PRE_FAST,0,&config));
        threads=workers.prepare(threadCount(w,h));
        astcenc_context* raw=nullptr;
        auto status=astcenc_context_alloc(&config,threads,&raw);
        if(status==ASTCENC_ERR_OUT_OF_MEM && threads>1) {
            threads=1;
            status=astcenc_context_alloc(&config,threads,&raw);
        }
        check(status);
        context.reset(raw);
    }

    unsigned threadCount(unsigned w,unsigned h) const {
        // astcenc distributes 16 blocks at a time. Keep several batches per
        // worker and let the small tail mips run on the installer thread.
        return std::max(1u,((w+block-1)/block)*((h+block-1)/block)/128);
    }

    void compress(TextureWorkers& workers,uint8_t* rgba,unsigned w,unsigned h,uint8_t* dest,
        const std::function<void()>& checkpoint,const Progress& progress,unsigned mip,unsigned levels) {
        const astcenc_swizzle swizzle{ASTCENC_SWZ_R,ASTCENC_SWZ_G,ASTCENC_SWZ_B,ASTCENC_SWZ_A};
        const unsigned columns=(w+block-1)/block,rows=(h+block-1)/block;
        const unsigned count=std::min(threads,threadCount(w,h));
        // Block-aligned strips give the JNI caller progress between jobs.
        // astcenc's own callbacks could run on any of the helper threads.
        const unsigned strip=std::max((rows+99)/100,(128*count+columns-1)/columns);
        for(unsigned row=0;row<rows;row+=strip) {
            const unsigned end=std::min(rows,row+strip);
            void* slice=rgba+size_t(row)*block*w*4;
            astcenc_image image{w,std::min(h,end*block)-row*block,1,ASTCENC_TYPE_U8,&slice};
            {
                CompressionScope scope(context.get());
                checkpoint();
                workers.run(count,[&](unsigned index) {
                    check(astcenc_compress_image(context.get(),&image,&swizzle,
                        dest+size_t(row)*columns*16,size_t(end-row)*columns*16,index));
                });
            }
            checkpoint();
            check(astcenc_compress_reset(context.get()));
            if(progress && end<rows) progress(mip,levels,100.0f*end/rows);
        }
    }
};

std::vector<uint8_t> convertMips(TextureWorkers& workers,const uint8_t* source,int format,int target,
    unsigned w,unsigned h,unsigned levels,unsigned factor,NormalMode normal,
    const std::function<void()>& checkpoint,const Progress& progress) {
    const unsigned width=std::max(1u,w/factor),height=std::max(1u,h/factor);
    AstcEncoder encoder(workers,target,width,height);
    std::vector<uint8_t> output;
    output.reserve(chainSize(target,width,height,levels));
    std::vector<uint8_t> rgba;
    for(unsigned m=0;m<levels;++m) {
        checkpoint();
        const unsigned sw=std::max(w>>m,1u),sh=std::max(h>>m,1u);
        const unsigned lw=std::max(width>>m,1u),lh=std::max(height>>m,1u);
        if(progress) progress(m+1,levels,0);
        const auto offset=output.size();
        output.resize(offset+mipSize(target,lw,lh));
        auto* dest=output.data()+offset;
        if(encoder.context) rgba.resize(size_t(lw)*lh*4);
        decodeMip(workers,source,format,sw,sh,factor,normal,encoder.context?rgba.data():dest,checkpoint);
        if(encoder.context) encoder.compress(workers,rgba.data(),lw,lh,dest,checkpoint,progress,m+1,levels);
        source+=mipSize(format,sw,sh);
        checkpoint();
        if(progress) progress(m+1,levels,100);
    }
    checkpoint();
    return output;
}

constexpr size_t kInstalledTextureLimit=64ull*1024*1024;
constexpr unsigned kInstalledTextureSize=8192;

bool DetectNormalCandidate(const J& texture, const uint8_t* source, int format, unsigned w, unsigned h) {
    if(format==27) return true; // BC5 is 100% 2-channel normal map
    std::string semantic=texture.value("semantic","");
    std::string encoding=texture.value("normal_encoding","");
    if(semantic=="normal" || encoding=="xy-unorm") return true;

    std::string name=texture.value("original_name","");
    for(auto& c:name) c=(char)std::tolower((unsigned char)c);
    if(name.find("_n.")!=std::string::npos || name.find("_n_")!=std::string::npos ||
       name.find("_norm")!=std::string::npos || name.find("_bump")!=std::string::npos ||
       (name.size()>=2 && name.compare(name.size()-2,2,"_n")==0)) {
        return true;
    }

    if((format==25 || format==4) && w>=16 && h>=16 && source!=nullptr) {
        alignas(16) uint8_t block[64]{};
        if(format==25) {
            bcdec_bc7(source,block,16);
            unsigned bDead=0,rgNormal=0;
            for(int i=0;i<16;++i) {
                uint8_t r=block[i*4], g=block[i*4+1], b=block[i*4+2];
                if(b<=5) bDead++;
                if(r>=90 && r<=165 && g>=90 && g<=165) rgNormal++;
            }
            if(bDead>=14 && rgNormal>=10) return true;
        } else if(format==4) {
            unsigned bDead=0,rgNormal=0;
            for(int i=0;i<16 && (i*4+3)<(int)w*(int)h*4;++i) {
                uint8_t r=source[i*4], g=source[i*4+1], b=source[i*4+2];
                if(b<=5) bDead++;
                if(r>=90 && r<=165 && g>=90 && g<=165) rgNormal++;
            }
            if(bDead>=14 && rgNormal>=10) return true;
        }
    }
    return false;
}
}

void CancelTextureCompression() {
    std::lock_guard<std::mutex> lock(activeMutex);
    if(activeContext) astcenc_compress_cancel(activeContext);
}

void ConvertInstalledTexture(TextureWorkers& workers,const J& manifest,J& texture,std::vector<uint8_t>& bytes,const J& rules,bool astc,
    const std::function<void()>& checkpoint,
    const std::function<void(unsigned, unsigned, float)>& progress) {
    const auto w=texture.at("width").get<unsigned>(), h=texture.at("height").get<unsigned>(), mips=texture.at("mips").get<unsigned>();
    int format=texture.at("format").get<int>(); bool srgb=texture.at("srgb").get<bool>();
    require(w && h && w<=32768 && h<=32768 && mips && mips<=16,"Invalid texture dimensions");
    const auto size=chainSize(format,w,h,mips);
    require(size==bytes.size(),"Texture mip byte count mismatch");
    const bool installable=w<=kInstalledTextureSize && h<=kInstalledTextureSize && size<=kInstalledTextureLimit;
    if(format>=48 && format<=50) {
        require(astc,"ASTC package requires an ASTC capable device");
        require(installable,"ASTC texture exceeds the Android 8192/64 MiB install limit");return;
    }
    std::string encoding=texture.value("normal_encoding",std::string{});
    std::string semantic=texture.value("semantic",std::string{});
    bool normal=semantic=="normal" || DetectNormalCandidate(texture, bytes.data(), format, w, h);
    const auto& target=manifest.at("target");
    const bool characterTarget=target.value("kind",std::string{"character"})=="character";
    auto owner=target.at(target.contains("kind")?"id":"character_id").get<std::string>();
    auto name=texture.at("original_name").get<std::string>();
    const J* rule=nullptr;
    if(characterTarget && rules.contains(owner) && rules.at(owner).contains(name)) {rule=&rules.at(owner).at(name);normal=true;}
    if(encoding.empty() && normal) {
        if(format==27) encoding="xy-unorm";
        else if(format==4) encoding="xyz-unorm";
        else if(format==25) encoding=rule?rule->value("bc7_encoding","xy-unorm"):"xy-unorm";
        else encoding="xy-unorm";
    }
    if(!encoding.empty()) {normal=true;srgb=false;}
    if(format==63) {
        require(!normal,"Single-channel normal unsupported");
        require(installable,"R8 texture exceeds the Android 8192/64 MiB install limit");return;
    }
    const int targetFormat=astc?(srgb?50:48):4;
    unsigned skip=0;
    auto levelsAfter=[&](unsigned s) {return s<mips?mips-s:1u;};
    while(std::max(std::max(w>>skip,1u),std::max(h>>skip,1u))>kInstalledTextureSize ||
          chainSize(targetFormat,std::max(w>>skip,1u),std::max(h>>skip,1u),levelsAfter(skip))>kInstalledTextureLimit) {
        require(++skip<16,"Texture cannot be reduced to the Android install limit");
    }
    const unsigned base=std::min(skip,mips-1),factor=1u<<(skip-base),levels=levelsAfter(skip);
    const auto normalMode=!normal?NormalMode::None:
        (encoding=="xy-unorm"?NormalMode::Reconstruct:NormalMode::MissingZ);
    bytes=convertMips(workers,bytes.data()+chainSize(format,w,h,base),format,targetFormat,
        std::max(w>>base,1u),std::max(h>>base,1u),levels,factor,normalMode,checkpoint,progress);
    texture["format"]=targetFormat;
    if(skip) {
        texture["width"]=std::max(w>>skip,1u);texture["height"]=std::max(h>>skip,1u);texture["mips"]=levels;
        texture["android_install_mip_skip"]=skip;
    }
    if(normal) {texture["semantic"]="normal";texture["normal_encoding"]="xyz-unorm";}
}

bool RepairNormalTexture(TextureWorkers& workers,const J& manifest,J& texture,std::vector<uint8_t>& bytes,bool astc,
    const std::function<void()>& checkpoint,
    const std::function<void(unsigned, unsigned, float)>& progress) {
    const auto w=texture.at("width").get<unsigned>(), h=texture.at("height").get<unsigned>(), mips=texture.at("mips").get<unsigned>();
    int format=texture.at("format").get<int>();
    if(!DetectNormalCandidate(texture,bytes.data(),format,w,h)) {
        return false; // Leave non-normal texture completely untouched!
    }
    std::string encoding=texture.value("normal_encoding",std::string{});
    if(encoding=="xyz-unorm" && (format==48 || format==4)) {
        return false; // Already repaired
    }
    require(w && h && w<=32768 && h<=32768 && mips && mips<=16,"Invalid texture dimensions");
    const auto size=chainSize(format,w,h,mips);
    require(size==bytes.size(),"Texture mip byte count mismatch");

    bytes=convertMips(workers,bytes.data(),format,astc?48:4,w,h,mips,1,
        NormalMode::Reconstruct,checkpoint,progress);
    texture["format"]=astc?48:4;
    texture["semantic"]="normal";
    texture["normal_encoding"]="xyz-unorm";
    return true;
}
}
