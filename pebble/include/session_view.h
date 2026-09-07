#pragma once
#include <atomic>

// One owner and ONE observer. The observer copies a snapshot and must not
// retain T beyond read(). Owner clears, waits for busy()==false, then frees T.
// Sequentially consistent ordering ensures a late reader sees nullptr, or the
// owner sees its lease. No lock or allocation on the audio worker.
template<class T> class SessionView {
  std::atomic<T*> pointer_{nullptr};
  std::atomic<bool> reading_{false};
public:
  void publish(T *p) { pointer_.store(p); }
  void clear() { pointer_.store(nullptr); }
  bool busy() const { return reading_.load(); }
  template<class F> void read(F snapshot) {
    reading_.store(true);
    T *p=pointer_.load();
    if(p) snapshot(*p);
    reading_.store(false);
  }
};
