#pragma once
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
namespace fo2render {
struct DiagnosticMark {
  uint64_t id;
  uint32_t requestedFrame;
  int64_t requestedUnixMs;
  double requestedElapsedMs;
};
// Host requests are consumed only by the render owner at a Present boundary.
// One pending request prevents unbounded work while a GPU readback is running.
class DiagnosticMarkQueue {
  std::mutex mutex;
  std::optional<DiagnosticMark> pending;
  uint64_t next=1;
public:
  static constexpr unsigned slots=8;
  std::optional<DiagnosticMark> request(uint32_t frame,int64_t unixMs,double elapsedMs){
    std::lock_guard<std::mutex> lock(mutex);
    if(pending)return {};
    pending=DiagnosticMark{next++,frame,unixMs,elapsedMs};return pending;
  }
  std::optional<DiagnosticMark> take(){
    std::lock_guard<std::mutex> lock(mutex);auto result=pending;pending.reset();return result;
  }
  static std::string slot(const DiagnosticMark& mark){return "slot-"+std::to_string((mark.id-1)%slots);}
};
}
