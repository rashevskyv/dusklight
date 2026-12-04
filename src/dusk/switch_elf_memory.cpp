// Code memory for src/dusk/mods/loader/elf_loader.cpp on the Switch 2 (kaiHEN).
//
// The image is staged and relocated in ordinary heap memory. kaihenMapJitImage (RO service, protocol 14+)
// then maps that heap at a free code address with a permission per page range (RX code, R read-only data and
// RELRO, RW data). The staging heap is inaccessible while mapped. No page is ever writable and executable.
//
// Nothing is unmapped while the game runs: a module that is turned off may still be on the stack or have
// callbacks registered. hen_release_mod_images() undoes every mapping at exit, after the mod threads stopped.
#ifdef __SWITCH__
#include "dusk/switch_elf_memory.hpp"

#include <switch.h>

#include "hen_kaihen.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace dusk::switchelf {
namespace {

constexpr uint64_t kPage = 0x1000;

struct Mapping {
    uint64_t code;
    uint64_t heap;
    uint64_t size;
};
constexpr int kMaxMappings = 256;
Mapping s_mappings[kMaxMappings];
int s_mappingCount = 0;

uint32_t horizon_perm(uint32_t elfPerm) {
    uint32_t p = 0;
    if (elfPerm & mods::elf::kPermR) p |= Perm_R;
    if (elfPerm & mods::elf::kPermW) p |= Perm_W;
    if (elfPerm & mods::elf::kPermX) p |= Perm_X;
    return p;
}

std::string hex(uint32_t rc) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%x", rc);
    return buf;
}

}  // namespace

std::optional<std::string> unavailable_reason() {
    if (!hen_kaihen_ready()) {
        return std::string("code memory needs kaiHEN protocol 14 or newer (") + hen_kaihen_status() + ")";
    }
    return std::nullopt;
}

bool CodeMemory::reserve(uint64_t size, uint64_t align, uint8_t*& staging, uint64_t& runtimeBase,
    std::string& error) {
    if (const auto why = unavailable_reason()) {
        error = *why;
        return false;
    }
    if (size == 0 || (size % kPage) != 0) {
        error = "image size is not whole pages";
        return false;
    }
    m_heap = std::aligned_alloc(std::max<uint64_t>(align, kPage), size);
    if (m_heap == nullptr) {
        error = "out of memory for the staging copy";
        return false;
    }
    virtmemLock();
    void* code = virtmemFindCodeMemory(size, kPage);
    m_reservation = code != nullptr ? virtmemAddReservation(code, size) : nullptr;
    virtmemUnlock();
    if (code == nullptr || m_reservation == nullptr) {
        std::free(m_heap);
        m_heap = nullptr;
        error = "no free code address range of that size";
        return false;
    }
    m_code = reinterpret_cast<uint64_t>(code);
    m_size = size;
    staging = static_cast<uint8_t*>(m_heap);
    runtimeBase = m_code;
    return true;
}

bool CodeMemory::publish(const std::vector<mods::elf::Protection>& ranges, std::string& error) {
    if (s_mappingCount >= kMaxMappings) {
        error = "too many mod images mapped";
        return false;
    }
    if (ranges.empty() || ranges.size() > 32) {
        error = "image has no page ranges, or more than 32";
        return false;
    }
    hen_image_range out[32];
    for (size_t i = 0; i < ranges.size(); ++i) {
        out[i] = {ranges[i].offset, ranges[i].size, horizon_perm(ranges[i].perm)};
    }
    armDCacheFlush(m_heap, m_size);
    const Result rc = hen_map_image(reinterpret_cast<void*>(m_code), m_heap, m_size, out, ranges.size());
    if (R_FAILED(rc)) {
        error = "kaihenMapJitImage failed: " + hex(rc);
        return false;
    }
    s_mappings[s_mappingCount++] = {m_code, reinterpret_cast<uint64_t>(m_heap), m_size};
    // From here the heap copy belongs to the mapping: never freed, never written.
    for (const auto& r : ranges) {
        if (r.perm & mods::elf::kPermX) {
            armICacheInvalidate(reinterpret_cast<void*>(m_code + r.offset), r.size);
        }
    }
    return true;
}

}  // namespace dusk::switchelf

// Undoes every image mapping. Returns how many failed; *released counts the others, *lastRc is the last failure.
extern "C" int hen_release_mod_images(int* released, uint32_t* lastRc) {
    using namespace dusk::switchelf;
    int failures = 0;
    for (int i = s_mappingCount - 1; i >= 0; --i) {
        const Mapping& m = s_mappings[i];
        const Result rc = hen_unmap_image(reinterpret_cast<void*>(m.code), reinterpret_cast<void*>(m.heap), m.size);
        if (R_FAILED(rc)) {
            ++failures;
            *lastRc = rc;
        } else {
            ++*released;
        }
    }
    s_mappingCount = 0;
    return failures;
}
#endif
