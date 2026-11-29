// Geometry shared by the skinning callback and the native tests.
struct SkeletonIkVector {
    float x=0, y=0, z=0;

    SkeletonIkVector operator+(SkeletonIkVector v) const { return {x+v.x,y+v.y,z+v.z}; }
    SkeletonIkVector operator-(SkeletonIkVector v) const { return {x-v.x,y-v.y,z-v.z}; }
    SkeletonIkVector operator*(float s) const { return {x*s,y*s,z*s}; }
    float Dot(SkeletonIkVector v) const { return x*v.x+y*v.y+z*v.z; }
    SkeletonIkVector Cross(SkeletonIkVector v) const {
        return {y*v.z-z*v.y,z*v.x-x*v.z,x*v.y-y*v.x};
    }
    float Length() const { return std::sqrt(Dot(*this)); }
};

SkeletonQuaternion InverseSkeletonRotation(const SkeletonQuaternion& q) {
    return {-q[0],-q[1],-q[2],q[3]};
}

bool NormalizeSkeletonRotation(SkeletonQuaternion& q) {
    float squared=0.f;
    for (float channel:q) squared+=channel*channel;
    if (!(squared>1e-8f) || !std::isfinite(squared)) return false;
    const float inverseLength=1.f/std::sqrt(squared);
    for (float& channel:q) channel*=inverseLength;
    return true;
}

SkeletonIkVector RotateSkeletonVector(const SkeletonQuaternion& q,SkeletonIkVector v) {
    const SkeletonIkVector imaginary{q[0],q[1],q[2]};
    const auto twiceCross=imaginary.Cross(v)*2.f;
    return v+twiceCross*q[3]+imaginary.Cross(twiceCross);
}

SkeletonIkVector SkeletonPerpendicular(SkeletonIkVector unit) {
    const SkeletonIkVector axis=std::abs(unit.x)<0.8f?SkeletonIkVector{1,0,0}:SkeletonIkVector{0,1,0};
    const auto cross=unit.Cross(axis);
    return cross*(1.f/cross.Length());
}

SkeletonQuaternion SkeletonRotationBetween(SkeletonIkVector from,SkeletonIkVector to) {
    from=from*(1.f/from.Length());
    to=to*(1.f/to.Length());
    const auto axis=from.Cross(to);
    const float dot=std::clamp(from.Dot(to),-1.f,1.f);
    const float sinAngle=axis.Length();
    if (sinAngle<1e-6f) {
        if (dot>=0.f) return {0,0,0,1};
        const auto perpendicular=SkeletonPerpendicular(from);
        return {perpendicular.x,perpendicular.y,perpendicular.z,0};
    }
    const float halfAngle=0.5f*std::atan2(sinAngle,dot);
    const auto imaginary=axis*(std::sin(halfAngle)/sinAngle);
    return {imaginary.x,imaginary.y,imaginary.z,std::cos(halfAngle)};
}

SkeletonQuaternion BlendSkeletonRotation(SkeletonQuaternion from,SkeletonQuaternion to,float weight) {
    float dot=0.f;
    for (size_t i=0;i<from.size();++i) dot+=from[i]*to[i];
    if (dot<0.f) for (float& channel:to) channel=-channel;
    float fromWeight=1.f-weight,toWeight=weight;
    if (std::abs(dot)<0.9995f) {
        const float angle=std::acos(std::abs(dot));
        const float sinAngle=std::sin(angle);
        fromWeight=std::sin(fromWeight*angle)/sinAngle;
        toWeight=std::sin(toWeight*angle)/sinAngle;
    }
    for (size_t i=0;i<from.size();++i) from[i]=from[i]*fromWeight+to[i]*toWeight;
    NormalizeSkeletonRotation(from);
    return from;
}

struct SkeletonTwoBoneSolution {
    SkeletonIkVector elbow, wrist, upper;
    bool clamped=false;
};

bool SolveSkeletonTwoBone(SkeletonIkVector shoulder,SkeletonIkVector elbow,SkeletonIkVector wrist,
    SkeletonIkVector target,float weight,float upperLength,float lowerLength,SkeletonTwoBoneSolution& solution) {
    const auto request=wrist+(target-wrist)*std::clamp(weight,0.f,1.f)-shoulder;
    const float requestedDistance=request.Length();
    if (!std::isfinite(requestedDistance) || !std::isfinite(upperLength) ||
        !std::isfinite(lowerLength) || upperLength<=1e-5f || lowerLength<=1e-5f) return false;

    const auto upper=elbow-shoulder;
    const auto arm=wrist-shoulder;
    const float armLength=arm.Length();
    const float upperCurrent=upper.Length();
    if (!std::isfinite(armLength) || !std::isfinite(upperCurrent) || upperCurrent<=1e-5f) return false;
    const auto direction=requestedDistance>1e-6f?request*(1.f/requestedDistance):
        (armLength>1e-6f?arm*(1.f/armLength):upper*(1.f/upperCurrent));
    const float minimum=std::abs(upperLength-lowerLength)+1e-6f;
    const float maximum=0.995f*(upperLength+lowerLength);
    if (minimum>maximum) return false;
    const float distance=std::clamp(requestedDistance,minimum,maximum);

    // Carry the existing elbow bend as the shoulder-to-wrist direction changes.
    auto pole=upper-direction*upper.Dot(direction);
    if (armLength>1e-6f) {
        const auto originalDirection=arm*(1.f/armLength);
        const auto originalPole=upper-originalDirection*upper.Dot(originalDirection);
        pole=RotateSkeletonVector(SkeletonRotationBetween(originalDirection,direction),originalPole);
    }
    const float poleLength=pole.Length();
    const auto bend=poleLength>1e-6f?pole*(1.f/poleLength):SkeletonPerpendicular(direction);

    const float along=(upperLength*upperLength-lowerLength*lowerLength+distance*distance)/(2.f*distance);
    const float height=std::sqrt(std::max(0.f,upperLength*upperLength-along*along));
    const auto upperDirection=direction*along+bend*height;
    solution={shoulder+upperDirection,shoulder+direction*distance,upperDirection,distance!=requestedDistance};
    return true;
}

bool SolveSkeletonTwoBoneRotations(const SkeletonTwoBoneSolution& solution,
    SkeletonIkVector upperDirection,SkeletonIkVector lowerOffset,
    const std::array<SkeletonQuaternion,3>& rotation,const SkeletonQuaternion& goalRotation,
    std::array<SkeletonQuaternion,3>& output) {
    output[0]=MultiplySkeletonRotation(SkeletonRotationBetween(upperDirection,solution.upper),rotation[0]);
    const auto newForearm=MultiplySkeletonRotation(output[0],rotation[1]);
    const auto lowerDirection=RotateSkeletonVector(newForearm,lowerOffset);
    const auto lowerRotation=MultiplySkeletonRotation(
        SkeletonRotationBetween(lowerDirection,solution.wrist-solution.elbow),newForearm);
    output[1]=MultiplySkeletonRotation(InverseSkeletonRotation(output[0]),lowerRotation);
    output[2]=MultiplySkeletonRotation(InverseSkeletonRotation(lowerRotation),goalRotation);
    for (auto& value:output) if (!NormalizeSkeletonRotation(value)) return false;
    return true;

}
