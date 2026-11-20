// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "graphics/texture_override/png_io.h"
#include "graphics/texture_override/resample.h"
#include "nightcap/runtime/text_file.h"
#include "sky_internal.h"

namespace nightcap::settings {

using namespace sky_internal;

PreviewMade MakePreview(const std::filesystem::path& library, std::string_view name, std::stop_token stop) {
  if (!ValidLibraryName(name)) return PreviewMade::kFailed;
  const std::optional<Faces> faces = PackFaces(library / std::string(name));
  if (!faces) return PreviewMade::kFailed;
  if (stop.stop_requested()) return PreviewMade::kCancelled;
  Result<graphics::RgbaImage> face = graphics::texture::ReadPng((*faces)[2]);
  if (!face) {
    return runtime::AtomicWritePrivate(NoPreviewMarker(library, name), "") ? PreviewMade::kUndecodable
                                                                           : PreviewMade::kFailed;
  }
  if (stop.stop_requested()) return PreviewMade::kCancelled;
  const std::uint32_t longest = std::max(face->width, face->height);
  const auto scaled = [&](std::uint32_t side) {
    return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::uint64_t{side} * kPreviewPixels / longest));
  };
  graphics::RgbaImage preview;
  if (longest <= kPreviewPixels) {
    preview = std::move(*face);
  } else if (!graphics::texture::ResampleRgba(*face, scaled(face->width), scaled(face->height), preview)) {
    return PreviewMade::kFailed;
  }
  const fs::path target = PreviewFile(library, name);
  fs::path part = target;
  part += ".part";
  std::error_code error;
  if (!graphics::texture::WritePng(part, preview)) {
    fs::remove(part, error);
    return PreviewMade::kFailed;
  }
  fs::rename(part, target, error);
  if (error) {
    fs::remove(part, error);
    return PreviewMade::kFailed;
  }
  return PreviewMade::kMade;
}

struct PreviewGenerator::State {
  fs::path library;
  Done done;
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<std::string> queue;
  bool busy = false;
  std::jthread worker;

  void Run(std::stop_token stop) {
    for (;;) {
      std::string name;
      {
        std::unique_lock lock(mutex);
        busy = false;
        if (!wake.wait(lock, stop, [&] { return !queue.empty(); })) return;
        name = std::move(queue.front());
        queue.pop_front();
        busy = true;
      }
      const PreviewMade made = MakePreview(library, name, stop);
      if (done) done(name, made);
    }
  }
};

PreviewGenerator::PreviewGenerator(std::filesystem::path library, Done done) : state_(std::make_unique<State>()) {
  state_->library = std::move(library);
  state_->done = std::move(done);
  state_->worker = std::jthread([state = state_.get()](std::stop_token stop) { state->Run(std::move(stop)); });
}

PreviewGenerator::~PreviewGenerator() {
  state_->worker.request_stop();
  state_->worker.join();
}

void PreviewGenerator::Enqueue(std::vector<std::string> names) {
  {
    std::lock_guard lock(state_->mutex);
    for (std::string& name : names) {
      if (std::ranges::find(state_->queue, name) == state_->queue.end()) state_->queue.push_back(std::move(name));
    }
  }
  state_->wake.notify_one();
}

bool PreviewGenerator::Idle() const {
  std::lock_guard lock(state_->mutex);
  return state_->queue.empty() && !state_->busy;
}

}
