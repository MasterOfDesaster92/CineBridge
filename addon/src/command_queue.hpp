// CineBridge Add-on – thread-sichere Befehlswarteschlange mit Ablauffrist.
// Der Pipe-Thread schiebt Befehle hinein, der Render-/COM-Thread holt sie ab. Befehle, die nicht innerhalb der
// Frist abgeholt werden (z. B. weil kein reshade_present kommt), werden mit Fehler `timeout` beantwortet.
#pragma once

#include <chrono>
#include <cstddef>
#include <deque>
#include <mutex>
#include <utility>
#include <vector>

namespace cinebridge {

template <typename T>
class CommandQueue {
public:
    using Clock = std::chrono::steady_clock;

    explicit CommandQueue(size_t max_size = 256) : max_size_(max_size) {}

    // false, wenn die Queue voll ist (Befehl wird nicht aufgenommen).
    bool push(T item, Clock::time_point now = Clock::now()) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (items_.size() >= max_size_) return false;
        items_.push_back({std::move(item), now});
        return true;
    }

    // Holt alle wartenden Befehle (in Eingangsreihenfolge).
    std::vector<T> drain() {
        std::vector<T> out;
        std::lock_guard<std::mutex> lock(mutex_);
        out.reserve(items_.size());
        for (auto& e : items_) out.push_back(std::move(e.item));
        items_.clear();
        return out;
    }

    // Entfernt und liefert Befehle, die länger als `timeout` warten.
    std::vector<T> expire(std::chrono::milliseconds timeout, Clock::time_point now = Clock::now()) {
        std::vector<T> out;
        std::lock_guard<std::mutex> lock(mutex_);
        while (!items_.empty() && now - items_.front().queued >= timeout) {
            out.push_back(std::move(items_.front().item));
            items_.pop_front();
        }
        return out;
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return items_.size();
    }

private:
    struct Entry {
        T item;
        Clock::time_point queued;
    };
    mutable std::mutex mutex_;
    std::deque<Entry> items_;
    size_t max_size_;
};

}  // namespace cinebridge
