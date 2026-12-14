#pragma once
#include <d3dcommon.h>

#include <atomic>
#include <vector>

// D3DCreateBlob: bytes on the heap behind the blob interface
class HeapBlob final : public IDxcBlob {
public:
    explicit HeapBlob(size_t size) : data_(size) {}
    HRESULT QueryInterface(REFIID, void** out) override {
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG AddRef() override { return ++refs_; }
    ULONG Release() override {
        ULONG left = --refs_;
        if (!left) delete this;
        return left;
    }
    LPVOID GetBufferPointer() override { return data_.data(); }
    SIZE_T GetBufferSize() override { return data_.size(); }

private:
    ~HeapBlob() = default;
    std::atomic<ULONG> refs_{1};
    std::vector<uint8_t> data_;
};

inline HRESULT D3DCreateBlob(size_t size, ID3DBlob** out) {
    *out = new HeapBlob(size);
    return S_OK;
}
