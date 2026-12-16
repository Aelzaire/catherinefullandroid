#pragma once
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>

namespace catherine::profile {
enum State { Idle, Start, Recording, Stop, Saving, Saved, Failed };
inline std::atomic<int> state{Idle},seconds_left{15};
inline std::mutex result_lock;
inline std::string saved_folder,saved_file;
inline std::atomic<int64_t> hide_at{0};
inline int64_t milliseconds(){
    using namespace std::chrono;
    return duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count();
}
inline void finish(int result) {
    hide_at.store(milliseconds()+8000);
    state.store(result);
}
inline int visible_state() {
    int s=state.load();
    if((s==Saved||s==Failed) && milliseconds()>=hide_at.load() && state.compare_exchange_strong(s,Idle))return Idle;
    return s;
}
inline void toggle() {
    int s=state.load();
    if(s==Saving || s==Start || s==Stop)return;
    state.compare_exchange_strong(s,s==Recording?Stop:Start);
}
inline const char* status() {
    int s=visible_state();
    if(s==Saved)return "Performance report saved";
    if(s==Failed)return "Performance report failed";
    if(s==Saving || s==Stop)return "Saving performance report";
    return s==Start || s==Recording?"Profiling (F7 to finish)":"";
}
}
