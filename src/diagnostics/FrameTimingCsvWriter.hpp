#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <deque>
#include <iostream>
#include <mutex>
#include <ostream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace reg::diagnostics {

// The stream is owned by the caller and must outlive the queue. Only the
// worker writes after start(); finish() joins before the caller closes it.
class FrameTimingCsvWriter final {
public:
    explicit FrameTimingCsvWriter(std::ostream& stream) : stream_(stream) {}
    ~FrameTimingCsvWriter() { finish(); }
    FrameTimingCsvWriter(const FrameTimingCsvWriter&) = delete;
    FrameTimingCsvWriter& operator=(const FrameTimingCsvWriter&) = delete;

    bool start(std::string_view header) {
        try {
            stream_ << header;
            stream_.flush();
            if (!stream_) { fail("header write/flush"); return false; }
            accepting_.store(true, std::memory_order_release);
            worker_ = std::thread([this] { run(); });
            return true;
        } catch (...) {
            fail("header or writer startup");
            return false;
        }
    }

    bool enabled() const noexcept { return accepting_.load(std::memory_order_acquire); }
    bool failed() const noexcept { return failed_.load(std::memory_order_acquire); }
    std::uint64_t droppedRows() const noexcept { return droppedRows_.load(); }
    std::uint64_t uncertainRows() const noexcept { return uncertainRows_.load(); }

    void enqueue(std::string line) {
        if (!enabled()) return;
        std::scoped_lock lock(mutex_);
        if (!enabled()) return;
        if (pending_.size() >= 16384U) {
            ++droppedRows_;
            return;
        }
        pending_.push_back(std::move(line));
    }

    void finish() noexcept {
        {
            std::scoped_lock lock(mutex_);
            accepting_.store(false, std::memory_order_release);
            stop_ = true;
        }
        changed_.notify_one();
        if (worker_.joinable()) worker_.join();
    }

    // Also called by the owner after a failed final file close.
    void fail(const char* stage, std::size_t uncertainBatch = 0) noexcept {
        {
            std::scoped_lock lock(mutex_);
            accepting_.store(false, std::memory_order_release);
            if (failed_.load(std::memory_order_relaxed)) return;
            uncertainRows_.store(uncertainBatch + pending_.size(), std::memory_order_relaxed);
            pending_.clear();
            stop_ = true;
            failed_.store(true, std::memory_order_release);
        }
        changed_.notify_one();
        try {
            std::cerr << "[timing] CSV " << stage
                      << " failed; trace incomplete, writer disabled; "
                      << uncertainRows() << " queued/batch rows unconfirmed or discarded\n";
        } catch (...) {}
    }

private:
    void run() noexcept {
        std::size_t activeBatch = 0;
        try {
            std::deque<std::string> batch;
            for (;;) {
                {
                    std::unique_lock lock(mutex_);
                    changed_.wait_for(lock, std::chrono::milliseconds{250},
                                      [this] { return stop_; });
                    pending_.swap(batch);
                    activeBatch = batch.size();
                    if (stop_ && batch.empty()) break;
                }
                if (batch.empty()) continue;
                for (const auto& line : batch) {
                    if (!(stream_ << line)) { fail("row write", batch.size()); return; }
                }
                stream_.flush();
                if (!stream_) { fail("batch flush", batch.size()); return; }
                batch.clear();
                activeBatch = 0;
            }
        } catch (...) {
            fail("writer exception", activeBatch);
        }
    }

    std::ostream& stream_;
    std::atomic_bool accepting_{false}, failed_{false};
    std::atomic_uint64_t droppedRows_{0}, uncertainRows_{0};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::string> pending_;
    bool stop_{false};
    std::thread worker_;
};

} // namespace reg::diagnostics
