// arena.h —— 第 7 章实战：Arena 内存池
//
// 核心思想：把"百万次小块 new"折叠成"少数几次大块 new"。
//   - bump 指针分配：块内游标顺移，O(1)，无元数据、无 free-list
//   - 大对象(> kBlockSize/4)单独成块，不挤占 bump 区（防浪费）
//   - 析构一次释放所有块 —— 节点不单独析构（前提见笔记: 对象须"自包含"）
//
// 对照 LevelDB arena.h：结构同源，差异在 blocks_ 用 vector 而非侵入式链表；
// memory_usage_ 用 atomic —— 为后续读写并发下的统计预留（呼应 ch04）。

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

class Arena {
public:
    static constexpr size_t kBlockSize = 4096;      // 常规块大小（LevelDB 同款）
    static constexpr size_t kAlign = 8;             // 返回指针 8 字节对齐

    Arena() = default;
    Arena(const Arena&) = delete;                   // 独占资源（ch03 的老规矩）
    Arena& operator=(const Arena&) = delete;
    ~Arena() {
        for (char* b : blocks_) delete[] b;         // 一次释放全部
    }

    char* allocate(size_t bytes) {
        bytes = align_up(bytes);
        if (bytes > alloc_remaining_) {
            return allocate_fallback(bytes);
        }
        char* p = alloc_ptr_;
        alloc_ptr_ += bytes;
        alloc_remaining_ -= bytes;
        return p;   // 计费只在块维度(见 allocate_new_block)——
                    // 逐请求与块总量双重计数会把用量算出两倍(实测翻过车)
    }

    // 已分配总内存（块总量 + 簿记指针），供 MemTable 水位判断用。
    // 口径 = arena 真实占用（LevelDB 同款），不是用户请求字节累加。
    size_t memory_usage() const {
        return memory_usage_.load(std::memory_order_relaxed);
    }

    size_t block_count() const { return blocks_.size(); }

private:
    static size_t align_up(size_t n) { return (n + kAlign - 1) & ~(kAlign - 1); }

    char* allocate_fallback(size_t bytes) {
        if (bytes > kBlockSize / 4) {
            // 大对象：单独成块。若塞进 bump 区，块内剩余空间会被它"绑架"
            return allocate_new_block(bytes);
        }
        // 常规对象：放弃当前块剩余空间（记录在"浪费"里），开新块
        alloc_ptr_ = allocate_new_block(kBlockSize);
        alloc_remaining_ = kBlockSize - bytes;
        char* p = alloc_ptr_;
        alloc_ptr_ += bytes;
        return p;
    }

    char* allocate_new_block(size_t block_bytes) {
        char* result = new char[block_bytes];
        blocks_.push_back(result);
        memory_usage_.fetch_add(block_bytes + sizeof(char*), std::memory_order_relaxed);
        return result;
    }

    char* alloc_ptr_ = nullptr;      // bump 游标
    size_t alloc_remaining_ = 0;     // 当前块剩余
    std::vector<char*> blocks_;      // 所有块的首地址
    std::atomic<size_t> memory_usage_{0};
};
