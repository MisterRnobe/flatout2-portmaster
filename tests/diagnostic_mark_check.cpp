#include "../runtime/render/diagnostic_mark.h"
#include <atomic>
#include <cassert>
#include <thread>
#include <vector>
#include <cstdio>
int main(){
  using namespace fo2render;DiagnosticMarkQueue queue;
  assert(!queue.take());auto first=queue.request(123,456,789.5);
  assert(first&&first->id==1&&!queue.request(124,457,790));
  auto captured=queue.take();assert(captured&&captured->requestedFrame==123&&captured->requestedUnixMs==456&&captured->requestedElapsedMs==789.5);
  assert(DiagnosticMarkQueue::slot(*captured)=="slot-0"&&!queue.take());
  for(unsigned id=2;id<=17;++id){auto mark=queue.request(id,0,0);assert(mark&&mark->id==id);assert(DiagnosticMarkQueue::slot(*mark)=="slot-"+std::to_string((id-1)%8));assert(queue.take()->id==id);}
  std::atomic<unsigned> accepted{0};std::vector<std::thread> threads;
  for(unsigned i=0;i<16;++i)threads.emplace_back([&]{if(queue.request(300,400,500))++accepted;});
  for(auto& thread:threads)thread.join();assert(accepted==1&&queue.take()->id==18&&!queue.take());
  std::puts("Diagnostic marks: request timestamps, render-owner consumption, bounded pending work, eight slots and concurrent requests passed");
}
