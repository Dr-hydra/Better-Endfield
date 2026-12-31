#pragma once
#include <algorithm>
#include <cmath>

namespace BetterEndfieldNext::CharacterPose {
// Time is monotonic seconds supplied by caller, independent of game timeScale.
// The last pose is displayed once before the next tick requests restoration.
class Clock {
public:
    void Start(double now,double duration,bool loop) {last_=now;time_=0;duration_=std::max(0.0,duration);loop_=loop;paused_=false;finished_=false;}
    void Pause(bool value,double now) {paused_=value;last_=now;}
    bool Advance(double now,double& seconds) {
        if(!std::isfinite(now) || now<last_ || finished_) return false;
        if(!paused_) time_+=now-last_;
        last_=now;
        if(loop_ && duration_>0) time_=std::fmod(time_,duration_);
        else if(time_>=duration_) {time_=duration_;finished_=true;}
        seconds=time_;return true;
    }
    bool Paused()const{return paused_;}
private:
    double last_=0,time_=0,duration_=0;
    bool loop_=false,paused_=false,finished_=false;
};
} // namespace BetterEndfieldNext::CharacterPose
