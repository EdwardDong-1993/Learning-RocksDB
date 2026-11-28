// skiplist.h —— 第 7 章改造版：节点从 Arena 分配
//
// 对比 ch06 的三个变化：
//   1. new_node() 用 placement new 在 arena 里构造节点，
//      next 指针数组与节点体同块连续分配（一次 allocate 拿下整个节点）
//   2. 析构交给 Arena 整池释放 —— 不再逐节点 delete
//   3. arena.memory_usage() 让"MemTable 用了多少内存"精确可查
//
// 重要的前提说明（笔记会展开）：Arena 不调用析构函数。节点里的
// std::string 拥有堆资源，长字符串会泄漏——本演示 key/value 都很短，
// 落在 string 的 SSO(栈内) 存储里，无泄漏。真实 MemTable 把整个 entry
// 编码成连续字节流放进 arena（无独立堆资源），从根上满足这个前提。

#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "arena.h"

class SkipList {
public:
    static constexpr int kMaxHeight = 16;

    SkipList() : head_(nullptr), cur_height_(1), rng_(0xdeadbeef) {
        head_ = new_node("", "", kMaxHeight);   // 哨兵：空 key 永远最前
    }

    ~SkipList() = default;   // 节点不逐个析构，Arena 整池释放（见文件头说明）

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    // 插入。不去重：同 key 会插入第二个节点，且排在旧节点之前
    // （get 命中最新值，旧节点滞留成垃圾；for_each 会看到两个同 key 节点）。
    // 这是"无版本号"的简化——LevelDB 的 Insert 契约是"调用方保证无重复"，
    // 正式 MemTable 用 (key, sequence) 组合键让重复在架构上不可能，ch09 升级。
    void insert(const std::string& key, const std::string& value) {
        Node* update[kMaxHeight];
        Node* p = head_;
        for (int i = cur_height_ - 1; i >= 0; --i) {
            while (p->next[i] != nullptr && p->next[i]->key < key) {
                p = p->next[i];
            }
            update[i] = p;
        }

        int height = random_height();

        if (height > cur_height_) {
            for (int i = cur_height_; i < height; ++i) {
                update[i] = head_;
            }
            cur_height_ = height;
        }

        Node* node = new_node(key, value, height);
        for (int i = 0; i < height; ++i) {
            node->next[i] = update[i]->next[i];
            update[i]->next[i] = node;
        }
        ++size_;
    }

    bool get(const std::string& key, std::string* out) const {
        Node* p = head_;
        for (int i = cur_height_ - 1; i >= 0; --i) {
            while (p->next[i] != nullptr && p->next[i]->key < key) {
                p = p->next[i];
            }
        }
        Node* cand = p->next[0];
        if (cand != nullptr && cand->key == key) {
            *out = cand->value;
            return true;
        }
        return false;
    }

    template <typename F>
    void for_each(F&& visit) const {
        for (Node* p = head_->next[0]; p != nullptr; p = p->next[0]) {
            visit(p->key, p->value);
        }
    }

    int current_height() const { return cur_height_; }
    size_t approx_size() const { return size_; }
    size_t memory_usage() const { return arena_.memory_usage(); }
    size_t block_count() const { return arena_.block_count(); }

private:
    struct Node {
        std::string key;
        std::string value;
        Node** next;    // 指向节点体后面的指针数组（同块连续）
    };

    // 节点布局: [ Node 体 | next[0] | next[1] | ... ] 一次 allocate 全拿下
    Node* new_node(const std::string& key, const std::string& value, int height) {
        const size_t next_off = (sizeof(Node) + Arena::kAlign - 1) & ~(Arena::kAlign - 1);
        char* mem = arena_.allocate(next_off + sizeof(Node*) * height);
        Node* n = new (mem) Node{key, value, nullptr};   // placement new
        n->next = reinterpret_cast<Node**>(mem + next_off);
        for (int i = 0; i < height; ++i) {
            n->next[i] = nullptr;
        }
        return n;
    }

    int random_height() {
        int h = 1;
        while (h < kMaxHeight && (rng_() & 1) == 1) {
            ++h;
        }
        return h;
    }

    Arena arena_;
    Node* head_;
    int cur_height_;
    size_t size_ = 0;
    std::mt19937_64 rng_;
};
