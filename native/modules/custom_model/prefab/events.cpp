#include "events.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>
#include <variant>

namespace BetterEndfieldNext::CustomModel::Prefab::Events {
namespace {
using Json=nlohmann::json;
using Value=std::variant<bool,double,std::string>;
using Variables=std::map<std::string,Value,std::less<>>;

void Expect(bool ok,const char* message) {
    if(!ok) throw std::invalid_argument(message);
}
std::string Name(const Json& j) {
    const auto& name=j.get_ref<const std::string&>();
    Expect(!name.empty() && name.find('\0')==name.npos,"expected a non-empty name");
    return name;
}
double Number(const Json& j) {
    Expect(j.is_number(),"expected a number");
    const auto value=j.get<double>();
    Expect(std::isfinite(value),"non-finite number");
    return value;
}
Value Literal(const Json& j) {
    if(j.is_boolean()) return j.get<bool>();
    if(j.is_string()) return j.get<std::string>();
    return Number(j);
}
uint64_t Milliseconds(const Json& j) {
    Expect(j.is_number_unsigned() || (j.is_number_integer() && j.get<int64_t>()>=0),
           "expected non-negative integer milliseconds");
    return j.get<uint64_t>();
}
float Field(const Json& j) {
    const auto value=Number(j);
    Expect(std::abs(value)<=std::numeric_limits<float>::max(),"number exceeds float range");
    return static_cast<float>(value);
}
template<size_t N> std::array<float,N> Vector(const Json& j,bool rgb=false) {
    Expect(j.is_array() && (j.size()==N || (rgb && j.size()==3)),"invalid vector length");
    std::array<float,N> out{};
    if(rgb) out.back()=1.f;
    for(size_t i=0;i<j.size();++i) out[i]=Field(j[i]);
    return out;
}

std::string ChildPath(const Json& j) {
    auto child=Name(j);
    const auto path="/"+child+"/";
    Expect(path.find("//")==path.npos && path.find("/../")==path.npos &&
           path.find("/./")==path.npos && path.find('\\')==path.npos,
           "expected a relative child path");
    return child;
}
int32_t Integer(const Json& j) {
    const auto n=Number(j);
    Expect(j.is_number_integer() && n>=INT32_MIN && n<=INT32_MAX,"expected signed 32-bit integer");
    return static_cast<int32_t>(n);
}
float Phase(const Json& j) {
    const auto n=Number(j);
    Expect(n>=0 && n<=1,"expected normalized time in [0,1]");
    return static_cast<float>(n);
}
using Quaternion=std::array<float,4>;
Quaternion Normalize(Quaternion q) {
    double length2=0;
    for(float v:q) length2+=double(v)*v;
    Expect(length2>0,"empty quaternion");
    const double inv=1.0/std::sqrt(length2);
    for(auto& v:q) v=static_cast<float>(v*inv);
    return q;
}
Quaternion ShortArc(const Quaternion& a,const Quaternion& b,double fraction) {
    double dot=0;
    for(size_t i=0;i<4;++i) dot+=double(a[i])*b[i];
    const double sign=dot<0?-1.:1.;
    dot=std::abs(dot);
    double left=1-fraction,right=fraction;
    if(dot<0.9995) {
        const double theta=std::acos(dot),inv=1./std::sin(theta);
        left=std::sin(left*theta)*inv;
        right=std::sin(right*theta)*inv;
    }
    Quaternion q{};
    for(size_t i=0;i<4;++i) q[i]=static_cast<float>(left*a[i]+right*sign*b[i]);
    return Normalize(q);
}

template<size_t N> struct Channel {
    using VectorType=std::array<float,N>;
    struct Key { float t; VectorType value; };
    std::vector<Key> keys;
    void Prepare() {
        std::stable_sort(keys.begin(),keys.end(),[](const Key& a,const Key& b){return a.t<b.t;});
        // Resolve duplicate times once. The last valid key for this channel wins.
        size_t count=0;
        for(const auto& key:keys) {
            if(count && keys[count-1].t==key.t) --count;
            keys[count++]=key;
        }
        keys.resize(count);
    }
    std::optional<VectorType> Sample(float t) const {
        if(keys.empty()) return {};
        if(keys.size()==1) return keys.front().value;
        if(t<keys.front().t || t>keys.back().t) return {};
        const auto hi=std::lower_bound(keys.begin(),keys.end(),t,[](const Key& k,float x){return k.t<x;});
        if(hi->t==t) return hi->value;
        const auto& lo=*(hi-1);
        const double fraction=(double(t)-lo.t)/(double(hi->t)-lo.t);
        if constexpr(N==4) return ShortArc(lo.value,hi->value,fraction);
        VectorType value{};
        for(size_t i=0;i<N;++i)
            value[i]=static_cast<float>((1-fraction)*lo.value[i]+fraction*hi->value[i]);
        return value;
    }
};
struct Track {
    std::string path;
    Channel<3> position,scale;
    Channel<4> rotation;
    float weight=1.f,fadeIn=0.f,fadeOut=0.f,first=1.f,last=0.f;
    bool absolute=false;
    void Prepare() {
        const auto include=[&](auto& channel) {
            channel.Prepare();
            const auto& keys=channel.keys;
            if (keys.empty()) return;
            // A single key is constant across the full animator cycle.
            first=std::min(first,keys.size()==1?0.f:keys.front().t);
            last=std::max(last,keys.size()==1?1.f:keys.back().t);
        };
        include(position);include(rotation);include(scale);
    }
    float Weight(float t) const {
        if (t<first || t>last) return 0.f;
        float factor=1.f;
        if (fadeIn>0.f) factor=std::min(factor,(t-first)/fadeIn);
        if (fadeOut>0.f) factor=std::min(factor,(last-t)/fadeOut);
        return weight*factor;
    }
};
struct Frame {
    int32_t id;
    float time;
    double cycle;
    bool loop;
    explicit Frame(MotionSample sample):id(sample.id),loop(sample.loop) {
        const float t=std::max(0.f,sample.normalized);
        cycle=loop?std::floor(t):0.;
        time=loop?static_cast<float>(t-cycle):std::min(t,1.f);
    }
};
bool MotionSignal(std::string_view event) {
    return event=="animation_enter" || event=="animation_exit" ||
           event=="animation_loop" || event=="animation_time";
}
bool MotionVariable(std::string_view key) {
    return key=="animation_id" || key=="animation_time" || key=="animation_cycle";
}
struct Condition {
    enum class Op { All, Any, Not, Eq, Ne, Lt, Le, Gt, Ge } op;
    std::vector<Condition> children;
    std::string key;
    Value operand;
    bool NeedsMotion() const {
        return MotionVariable(key) || std::any_of(children.begin(),children.end(),
            [](const auto& child){return child.NeedsMotion();});
    }
    bool Matches(const Variables& vars,std::string_view state,const std::optional<Frame>& frame) const {
        const auto test=[&](const auto& c){return c.Matches(vars,state,frame);};
        if(op==Op::All) return std::all_of(children.begin(),children.end(),test);
        if(op==Op::Any) return std::any_of(children.begin(),children.end(),test);
        if(op==Op::Not) return !test(children.front());
        if(key=="state") {
            const auto* name=std::get_if<std::string>(&operand);
            return name && (op==Op::Eq?state==*name:op==Op::Ne && state!=*name);
        }
        Value sampled;
        const Value* source=nullptr;
        if(MotionVariable(key)) {
            if(!frame) return false;
            sampled=key=="animation_id"?double(frame->id):key=="animation_time"?double(frame->time):frame->cycle;
            source=&sampled;
        } else {
            const auto item=vars.find(key);
            if(item==vars.end()) return false;
            source=&item->second;
        }
        const auto& value=*source;
        if(op==Op::Eq) return value==operand;
        if(op==Op::Ne) return value!=operand;
        const auto* lhs=std::get_if<double>(&value);
        const auto* rhs=std::get_if<double>(&operand);
        if(!lhs || !rhs) return false;
        if(op==Op::Lt) return *lhs<*rhs;
        if(op==Op::Le) return *lhs<=*rhs;
        if(op==Op::Gt) return *lhs>*rhs;
        return *lhs>=*rhs;
    }
};
Condition ParseCondition(const Json& node,unsigned depth=0) {
    using Op=Condition::Op;
    // The same nesting limit used when reading BEM manifest JSON.
    Expect(depth<=48 && node.is_object() && node.size()==1,"invalid condition");
    const auto& key=node.begin().key();
    const auto& args=node.begin().value();
    Condition c{};
    if(key=="all" || key=="any") {
        c.op=key=="all"?Op::All:Op::Any;
        Expect(args.is_array() && !args.empty(),"expected a condition list");
        for(const auto& child:args) c.children.push_back(ParseCondition(child,depth+1));
    } else if(key=="not") {
        c.op=Op::Not;
        c.children.push_back(ParseCondition(args,depth+1));
    } else {
        if(key=="eq") c.op=Op::Eq;
        else if(key=="ne") c.op=Op::Ne;
        else if(key=="lt") c.op=Op::Lt;
        else if(key=="le") c.op=Op::Le;
        else if(key=="gt") c.op=Op::Gt;
        else if(key=="ge") c.op=Op::Ge;
        else throw std::invalid_argument("unsupported condition");
        Expect(args.is_array() && args.size()==2,"expected [name, value]");
        c.key=Name(args[0]);
        c.operand=Literal(args[1]);
        if(c.key=="animation_time" && args[1].is_number()) c.operand=double(Field(args[1]));
    }
    return c;
}

struct Assign { std::string key; Value value; bool add; };
struct Transition { std::string target; };
using Command=std::variant<Assign,Transition,Action>;
struct Rule {
    std::string state;
    std::optional<Condition> when;
    std::vector<Command> actions;
    uint64_t delay{},interval{};
    float at{};
};

Command ParseCommand(const Json& j) {
    const auto op=Name(j.at("op"));
    if(op=="state") return Transition{Name(j.at("value"))};
    if(op=="set" || op=="add") {
        auto key=Name(j.at("var"));
        Expect(key!="state","use the state action to change state");
        auto value=Literal(j.at("value"));
        Expect(op!="add" || std::holds_alternative<double>(value),"add expects a number");
        return Assign{std::move(key),std::move(value),op=="add"};
    }
    Expect(op=="active" || op=="trs" || op=="light" || op=="particle" ||
           op=="trail" || op=="cloth" || op=="material","unsupported visual action");
    Action action;
    if (op=="cloth" && j.contains("group")) action.cloth_group=Name(j.at("group"));
    else action.path=ChildPath(j.at("path"));
    if(op=="active") {
        action.kind=Action::Kind::Active;
        action.active=j.at("value").get<bool>();
    } else if(op=="particle") {
        action.kind=Action::Kind::Particle;
        action.playing=j.at("playing").get<bool>();
    } else if(op=="cloth") {
        action.kind=Action::Kind::Cloth;
        action.enabled=j.at("enabled").get<bool>();
    } else if(op=="trail") {
        action.kind=Action::Kind::Trail;
        if(j.contains("enabled")) action.enabled=j.at("enabled").get<bool>();
        if(j.contains("time")) action.trail_time=Field(j.at("time"));
        if(j.contains("start_width")) action.start_width=Field(j.at("start_width"));
        if(j.contains("end_width")) action.end_width=Field(j.at("end_width"));
        Expect(action.enabled || action.trail_time || action.start_width || action.end_width,"empty trail action");
    } else if(op=="material") {
        action.kind=Action::Kind::Material;
        if(j.contains("slot")) action.slot=Integer(j.at("slot"));
        Expect(action.slot>=0,"negative material slot");
        action.property=Name(j.at("property"));
        if (j.at("value").is_array()) action.color=Vector<4>(j.at("value"),true);
        else action.scalar=Field(j.at("value"));
    } else if(op=="trs") {
        action.kind=Action::Kind::Trs;
        if(j.contains("position")) action.position=Vector<3>(j.at("position"));
        if(j.contains("scale")) action.scale=Vector<3>(j.at("scale"));
        if(j.contains("rotation")) action.rotation=Normalize(Vector<4>(j.at("rotation")));
        Expect(action.position || action.rotation || action.scale,"empty trs action");
    } else {
        action.kind=Action::Kind::Light;
        if(j.contains("enabled")) action.enabled=j.at("enabled").get<bool>();
        if(j.contains("intensity")) action.intensity=Field(j.at("intensity"));
        if(j.contains("range")) action.range=Field(j.at("range"));
        if(j.contains("color")) action.color=Vector<4>(j.at("color"),true);
        Expect(action.enabled || action.intensity || action.range || action.color,"empty light action");
    }
    return action;
}
} // namespace

struct Program {
    std::string initial="default";
    Variables variables;
    VisualTargets targets;
    std::map<std::string,std::vector<Rule>,std::less<>> signals;
    std::vector<Rule> timers;
    std::optional<MotionSource> motion;
    std::map<int32_t,std::vector<Track>> tracks;
    std::vector<Rule> points;
};

namespace {
void CompileMotion(const Json& motion,Program& program,MotionSource& source,const auto& warn) {
    if(!motion.is_object()) {warn("motion must be an object");return;}
    if(auto it=motion.find("animator");it!=motion.end() && *it!="") {
        try {source.animator=ChildPath(*it);}
        catch(const std::exception& e) {warn("motion.animator: "+std::string(e.what()));}
    }
    if(auto it=motion.find("layer");it!=motion.end()) {
        try {
            const int32_t layer=Integer(*it);
            Expect(layer>=0,"expected a non-negative layer");
            source.layer=layer;
        } catch(const std::exception& e) {warn("motion.layer: "+std::string(e.what()));}
    }
    if(auto it=motion.find("loop");it!=motion.end()) {
        if(it->is_boolean()) source.loop=it->get<bool>();
        else warn("motion.loop ignored (expected true or false)");
    }
    const auto rows=motion.find("tracks");
    if(rows==motion.end()) return;
    if(!rows->is_array()) {warn("motion.tracks must be an array");return;}
    std::set<std::string> paths;
    for(size_t i=0;i<rows->size();++i) {
        const auto label="motion.tracks["+std::to_string(i)+"]";
        const auto& row=(*rows)[i];
        try {
            const auto id=Integer(row.at("state_id"));
            Track track;
            track.path=ChildPath(row.at("path"));
            if (const auto mode=row.find("mode");mode!=row.end()) {
                Expect(*mode=="delta" || *mode=="override","expected delta or override mode");
                track.absolute=*mode=="override";
            }
            const auto setting=[&](const char* key,float& value) {
                auto field=row.find(key);
                if (field==row.end()) return;
                try {
                    const auto raw=Number(*field);
                    value=static_cast<float>(std::clamp(raw,0.,1.));
                    if (raw<0 || raw>1) warn(label+"."+key+" clamped to [0,1]");
                } catch (const std::exception&) {warn(label+"."+key+" ignored (expected a finite number)");}
            };
            setting("weight",track.weight);
            setting("fade_in",track.fadeIn);
            setting("fade_out",track.fadeOut);
            if (track.weight==0.f) continue;
            const auto& keys=row.at("keys");
            Expect(keys.is_array() && !keys.empty(),"expected keyframes");
            for(size_t k=0;k<keys.size();++k) {
                const auto& key=keys[k];
                const auto issue=[&](const std::string& message) {
                    warn(label+".keys["+std::to_string(k)+"]: "+message);
                };
                float t{};
                try {t=Phase(key.at("t"));}
                catch(const std::exception& e) {issue(e.what());continue;}
                bool found=false;
                const auto channel=[&](const char* name,auto& target,auto parse) {
                    auto value=key.find(name);
                    if(value==key.end()) return;
                    found=true;
                    try {target.keys.push_back({t,parse(*value)});}
                    catch(const std::exception& e) {issue(std::string(name)+" "+e.what());}
                };
                const auto vec=[](const Json& v){return Vector<3>(v);};
                channel("position",track.position,vec);
                channel("scale",track.scale,vec);
                channel("rotation",track.rotation,[](const Json& v){return Normalize(Vector<4>(v));});
                if(!found) issue("missing TRS channels");
            }
            if(track.position.keys.empty() && track.rotation.keys.empty() && track.scale.keys.empty()) continue;
            track.Prepare();
            if(paths.insert(track.path).second) source.paths.push_back(track.path);
            program.tracks[id].push_back(std::move(track));
        } catch(const std::exception& e) {warn(label+": "+e.what());}
    }
}
} // namespace

std::shared_ptr<const Program> Compile(const Json& events,std::vector<std::string>* warnings) {
    if(events.is_null() || events.empty()) return {};
    const auto warn=[&](const std::string& message) {
        if(warnings) warnings->push_back("events."+message);
    };
    auto program=std::make_shared<Program>();
    MotionSource source;
    if(auto motion=events.find("motion");motion!=events.end())
        CompileMotion(*motion,*program,source,warn);
    bool needsMotion=!program->tracks.empty();
    if(auto it=events.find("initial");it!=events.end()) {
        try {program->initial=Name(*it);}
        catch(const std::exception& e) {warn("initial: "+std::string(e.what()));}
    }
    if(auto it=events.find("variables");it!=events.end()) {
        if(!it->is_object()) warn("variables must be an object");
        else for(const auto& [key,value]:it->items()) {
            try {
                Expect(!key.empty() && key!="state","invalid variable name");
                program->variables.emplace(key,Literal(value));
            } catch(const std::exception& e) {warn("variables."+key+": "+e.what());}
        }
    }
    const auto rows=events.find("rules");
    if(rows!=events.end() && !rows->is_array()) warn("rules must be an array");
    const auto count=rows!=events.end() && rows->is_array()?rows->size():0;
    for(size_t index=0;index<count;++index) {
        const auto& row=(*rows)[index];
        const auto label="rules["+std::to_string(index)+"]";
        try {
            Rule rule;
            const auto event=Name(row.at("on"));
            if(row.contains("state")) rule.state=Name(row.at("state"));
            if(row.contains("when")) rule.when=ParseCondition(row.at("when"));
            if(event=="animation_time") rule.at=Phase(row.at("at"));
            else if(event=="timer") {
                if(row.contains("every_ms")) rule.interval=Milliseconds(row.at("every_ms"));
                rule.delay=row.contains("after_ms")?Milliseconds(row.at("after_ms")):rule.interval;
            }
            const auto& actions=row.at("actions");
            Expect(actions.is_array(),"actions must be an array");
            for(size_t i=0;i<actions.size();++i) {
                try {
                    rule.actions.push_back(ParseCommand(actions[i]));
                    if (auto* visual=std::get_if<Action>(&rule.actions.back())) {
                        if (visual->cloth_group.empty()) program->targets.paths.insert(visual->path);
                        else program->targets.cloth_groups.insert("BE_Cloth_"+visual->cloth_group);
                    }
                }
                catch(const std::exception& e) {warn(label+".actions["+std::to_string(i)+"]: "+e.what());}
            }
            if(rule.actions.empty()) continue;
            needsMotion|=MotionSignal(event) || (rule.when && rule.when->NeedsMotion());
            if(event=="animation_time") program->points.push_back(std::move(rule));
            else if(event=="timer") program->timers.push_back(std::move(rule));
            else program->signals[event].push_back(std::move(rule));
        } catch(const std::exception& e) {warn(label+": "+e.what());}
    }
    if(needsMotion) {
        program->motion=std::move(source);
        std::stable_sort(program->points.begin(),program->points.end(),
            [](const Rule& a,const Rule& b){return a.at<b.at;});
    } else if(program->timers.empty() && program->signals.empty()) return {};
    return program;
}

// Variables, deadlines and the active state belong to one attached instance.
// State names refer to immutable program storage, never to caller-owned JSON.
struct Instance::Runtime {
    explicit Runtime(std::shared_ptr<const Program> p):program(std::move(p)),due(program->timers.size()) {}
    std::shared_ptr<const Program> program;
    Variables values;
    std::string_view state,requested;
    uint64_t now{};
    using Deadline=std::optional<uint64_t>;
    std::vector<Deadline> due;
    Deadline earliest,lastTick;
    std::optional<Frame> frame;
    std::unique_ptr<Action> relative;
    bool active{},busy{};

    // A Unity write can synchronously call back into the owner. Such a call
    // must not reenter the same rule set before this delivery finishes.
    struct Guard {
        Runtime& runtime;
        explicit Guard(Runtime& r):runtime(r) {r.busy=true;}
        ~Guard() {runtime.busy=false;}
    };
    Deadline After(uint64_t delay) const {
        if(delay>std::numeric_limits<uint64_t>::max()-now) return {};
        return now+delay;
    }
    void Observe(Deadline deadline) {
        if(deadline && (!earliest || *deadline<*earliest)) earliest=deadline;
    }
    void Arm(bool entering) {
        earliest.reset();
        for(size_t i=0;i<due.size();++i) {
            const auto& rule=program->timers[i];
            if(!rule.state.empty()) due[i]=rule.state==state?After(rule.delay):Deadline{};
            else if(entering) due[i]=After(rule.delay);
            Observe(due[i]);
        }
    }
    void Execute(const Rule& rule,const Sink& sink) {
        if((!rule.state.empty() && rule.state!=state) ||
           (rule.when && !rule.when->Matches(values,state,frame))) return;
        for(const auto& cmd:rule.actions) {
            if(const auto* write=std::get_if<Assign>(&cmd)) {
                if(!write->add) values.insert_or_assign(write->key,write->value);
                else {
                    auto it=values.try_emplace(write->key,0.).first;
                    if(auto* value=std::get_if<double>(&it->second)) {
                        const auto sum=*value+std::get<double>(write->value);
                        if(std::isfinite(sum)) *value=sum;
                    }
                }
            } else if(const auto* transition=std::get_if<Transition>(&cmd)) requested=transition->target;
            else if(sink) {
                try {sink(std::get<Action>(cmd));}
                catch(...) { /* A missing or unwritable node affects only this action. */ }
            }
        }
    }
    void Signal(std::string_view event,const Sink& sink) {
        const auto it=program->signals.find(event);
        if(it!=program->signals.end()) for(const auto& rule:it->second) Execute(rule,sink);
    }
    void TransitionStates(const Sink& sink) {
        // Finish each event's ordered actions before changing state. Last
        // request wins. Visit each state at most once per dispatch so even
        // cyclic state_enter rules cannot recurse or spin in one frame.
        if(requested.empty() || requested==state) {requested={};return;}
        std::set<std::string_view> visited{state};
        while(!requested.empty()) {
            const auto next=std::exchange(requested,{});
            if(!visited.insert(next).second) break;
            Signal("state_exit",sink);
            state=next;
            Arm(false);
            Signal("state_enter",sink);
        }
    }
    void EndAnimation(const Sink& sink) {
        if(!frame) return;
        Signal("animation_exit",sink);
        TransitionStates(sink);
        frame.reset();
    }
    void Points(float after,float through,const Sink& sink) {
        const auto& points=program->points;
        if(points.empty() || through<=after) return;
        auto it=std::upper_bound(points.begin(),points.end(),after,[](float t,const Rule& r){return t<r.at;});
        while(it!=points.end() && it->at<=through) {
            // Simultaneous keys share the same state, as in a signal dispatch.
            const float at=it->at;
            do {Execute(*it++,sink);} while(it!=points.end() && it->at==at);
            TransitionStates(sink);
        }
    }
    void SampleTracks(const Sink& delta) {
        if(!delta || program->tracks.empty()) return;
        const auto group=program->tracks.find(frame->id);
        if(group==program->tracks.end()) return;
        if(!relative) {
            relative=std::make_unique<Action>();
            relative->kind=Action::Kind::Trs;
        }
        for(const auto& track:group->second) {
            relative->motion_weight=track.Weight(frame->time);
            if (!(relative->motion_weight>0.f)) continue;
            relative->motion_override=track.absolute;
            relative->position=track.position.Sample(frame->time);
            relative->rotation=track.rotation.Sample(frame->time);
            relative->scale=track.scale.Sample(frame->time);
            if(!relative->position && !relative->rotation && !relative->scale) continue;
            relative->path=track.path;
            try {delta(*relative);}
            catch(...) { /* Other tracks can still be applied. */ }
        }
    }
};

Instance::Instance(std::shared_ptr<const Program> p) {
    if(p) runtime_=std::make_unique<Runtime>(std::move(p));
}
Instance::~Instance()=default;
Instance::Instance(Instance&&) noexcept=default;
Instance& Instance::operator=(Instance&&) noexcept=default;
bool Instance::Active() const noexcept {return runtime_ && runtime_->active;}
bool Instance::HasTimers() const noexcept {return Active() && runtime_->earliest.has_value();}
std::string_view Instance::State() const noexcept {return Active()?runtime_->state:std::string_view{};}
const MotionSource* Instance::Motion() const noexcept {
    return runtime_ && runtime_->program->motion?&*runtime_->program->motion:nullptr;
}
const VisualTargets* Instance::Targets() const noexcept {
    return runtime_?&runtime_->program->targets:nullptr;
}

void Instance::Enter(uint64_t nowMs,const Sink& sink,const std::map<std::string,std::string>& options) {
    if(!runtime_ || runtime_->busy || runtime_->active) return;
    auto& r=*runtime_;
    Runtime::Guard guard(r);
    r.values=r.program->variables;
    for(const auto& [name,value]:options) r.values.try_emplace(name,value);
    r.now=nowMs;
    r.state=r.program->initial;
    r.active=true;
    r.lastTick.reset();
    r.Arm(true);
    r.Signal("enter",sink);
    r.Signal("state_enter",sink);
    r.TransitionStates(sink);
}

void Instance::Emit(std::string_view name,uint64_t nowMs,const Sink& sink) {
    if(!Active() || runtime_->busy || name=="timer" || name=="enter" || name=="exit" ||
        name=="state_enter" || name=="state_exit" || MotionSignal(name)) return;
    auto& r=*runtime_;
    Runtime::Guard guard(r);
    r.now=std::max(r.now,nowMs);
    r.Signal(name,sink);
    r.TransitionStates(sink);
}

void Instance::Animate(std::optional<MotionSample> sample,uint64_t nowMs,const Sink& sink,const Sink& delta) {
    if(!Active() || !Motion() || runtime_->busy) return;
    auto& r=*runtime_;
    r.now=std::max(r.now,nowMs);
    Runtime::Guard guard(r);
    if(!sample || !std::isfinite(sample->normalized)) {
        r.EndAnimation(sink);
        return;
    }
    if (r.program->motion->loop.has_value()) sample->loop=*r.program->motion->loop;
    const Frame next(*sample);
    if(!r.frame || r.frame->id!=next.id || r.frame->loop!=next.loop ||
       next.cycle<r.frame->cycle || (next.cycle==r.frame->cycle && next.time<r.frame->time)) {
        r.EndAnimation(sink);
        r.frame=next;
        r.Signal("animation_enter",sink);
        r.TransitionStates(sink);
        // Attach at the sampled pose. Fire an exact key but never replay a
        // prefix of an action that started before this instance was visible.
        // A predecessor of zero can be flushed back to zero by the host.
        r.Points(next.time==0.f?-1.f:std::nextafter(next.time,0.f),next.time,sink);
    } else {
        const Frame previous=*r.frame;
        r.frame=next;
        if(next.cycle==previous.cycle) {
            r.Points(previous.time,next.time,sink);
        } else {
            // At most one occurrence per key, even across a long stall.
            // Keep the last crossed tail, then the boundary and current head.
            const float start=next.cycle-previous.cycle>1?next.time:std::max(previous.time,next.time);
            r.Points(start,1.f,sink);
            r.Signal("animation_loop",sink);
            r.TransitionStates(sink);
            r.Points(-1.f,next.time,sink);
        }
    }
    // The host restores the previous frame before every call. Multiple
    // render frames may share a clock tick, including a paused Animator.
    r.SampleTracks(delta);
}

void Instance::Tick(uint64_t nowMs,const Sink& sink) {
    if(!HasTimers() || runtime_->busy) return;
    auto& r=*runtime_;
    r.now=std::max(r.now,nowMs);
    if(r.now<*r.earliest || r.lastTick==r.now) return;
    Runtime::Guard guard(r);
    r.lastTick=r.now;
    r.earliest.reset();
    for(size_t i=0;i<r.due.size();++i) {
        auto& deadline=r.due[i];
        if(!deadline) continue;
        if(*deadline<=r.now) {
            const auto& rule=r.program->timers[i];
            // Keep the authored phase across long frames. Fire at most once
            // per timer and never replay all missed intervals at catch-up.
            if(rule.interval) deadline=r.After(rule.interval-(r.now-*deadline)%rule.interval);
            else deadline.reset();
            r.Execute(rule,sink);
        }
        r.Observe(deadline);
    }
    r.TransitionStates(sink);
}

void Instance::Exit(uint64_t nowMs,const Sink& sink) {
    if(!Active() || runtime_->busy) return;
    auto& r=*runtime_;
    Runtime::Guard guard(r);
    r.now=std::max(r.now,nowMs);
    r.EndAnimation(sink);
    r.Signal("state_exit",sink);
    r.Signal("exit",sink);
    r.active=false;
    r.earliest.reset();
    r.requested={};
    r.values.clear();
}

} // namespace BetterEndfieldNext::CustomModel::Prefab::Events
