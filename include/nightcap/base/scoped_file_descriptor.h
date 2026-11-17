// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#ifndef NIGHTCAP_SCOPED_FILE_DESCRIPTOR_H_
#define NIGHTCAP_SCOPED_FILE_DESCRIPTOR_H_

#include <unistd.h>

namespace nightcap {

// Closes a file descriptor when it leaves scope. Negative values are ignored.
class ScopedFileDescriptor final {
 public:
  explicit ScopedFileDescriptor(int descriptor = -1)
      : descriptor_(descriptor) {}
  ~ScopedFileDescriptor() {
    if (descriptor_ >= 0) {
      close(descriptor_);
    }
  }

  ScopedFileDescriptor(const ScopedFileDescriptor&) = delete;
  ScopedFileDescriptor& operator=(const ScopedFileDescriptor&) = delete;
  ScopedFileDescriptor(ScopedFileDescriptor&& other) noexcept : descriptor_(other.release()) {}
  ScopedFileDescriptor& operator=(ScopedFileDescriptor&& other) noexcept {
    if (this != &other) {
      if (descriptor_ >= 0) close(descriptor_);
      descriptor_ = other.release();
    }
    return *this;
  }

  int get() const { return descriptor_; }
  int release() {
    const int descriptor = descriptor_;
    descriptor_ = -1;
    return descriptor;
  }

 private:
  int descriptor_ = -1;
};

}  // namespace nightcap

#endif  // NIGHTCAP_SCOPED_FILE_DESCRIPTOR_H_
