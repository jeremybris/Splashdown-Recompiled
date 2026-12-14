#pragma once
// Microsoft::WRL::ComPtr, as much of it as the shared renderer code uses
#include <cstddef>
#include <utility>

namespace Microsoft::WRL {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ComPtr(std::nullptr_t) {}
    ComPtr(T* p) : p_(p) { Add(); }
    ComPtr(const ComPtr& o) : p_(o.p_) { Add(); }
    ComPtr(ComPtr&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
    ~ComPtr() { Reset(); }
    ComPtr& operator=(const ComPtr& o) {
        if (p_ != o.p_) {
            Reset();
            p_ = o.p_;
            Add();
        }
        return *this;
    }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) {
            Reset();
            p_ = std::exchange(o.p_, nullptr);
        }
        return *this;
    }
    ComPtr& operator=(std::nullptr_t) {
        Reset();
        return *this;
    }
    T* Get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T** GetAddressOf() { return &p_; }
    T** ReleaseAndGetAddressOf() {
        Reset();
        return &p_;
    }
    T** operator&() { return ReleaseAndGetAddressOf(); }
    void Reset() {
        if (T* p = std::exchange(p_, nullptr)) p->Release();
    }
    T* Detach() { return std::exchange(p_, nullptr); }
    void Attach(T* p) {
        Reset();
        p_ = p;
    }

private:
    void Add() {
        if (p_) p_->AddRef();
    }
    T* p_ = nullptr;
};

template <typename T>
bool operator==(const ComPtr<T>& a, std::nullptr_t) { return !a.Get(); }
template <typename T>
bool operator!=(const ComPtr<T>& a, std::nullptr_t) { return a.Get() != nullptr; }

}  // namespace Microsoft::WRL
