// skiplist.h —— 第 8 章视图化改造：key/value 改为 string_view
//
// 相比 ch07 版的关键变化：节点只持有"视图"（指针+长度），
// 视图指向 Arena 里的 entry 字节 —— 节点自身不拥有任何堆资源，
// 满足 ch07 契约（arena 无析构 → 对象自包含），整池释放天然安全。
//
// 代价是调用方契约：insert 进来的视图，其背后内存必须比跳表活得更久
// （在我们的架构里 = arena 里的 entry，生命周期与 MemTable 一致）。

#pragma once

#include <cstdint>
#include <random>
#include <string_view>

#include "arena.h"

class SkipList {
public:
    static constexpr int kMaxHeight = 16;

    // arena 由外部（MemTable）持有 —— 生命周期管理权与分配权分离,
    // 析构顺序保证: MemTable 的 arena_ 声明在 table_ 之前, 后析构,
    // 跳表视图总是先于其指向的内存失效
    explicit SkipList(Arena* arena)
        : arena_(arena), head_(nullptr), cur_height_(1), rng_(0xdeadbeef) {
        head_ = new_node(std::string_view{}, std::string_view{}, kMaxHeight);
    }

    ~SkipList() = default;   // 视图无资源, arena 整池释放

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    // 插入。不去重：同 key 插入第二个节点且排在前（无版本号的语义靠
    // MemTable 的 internal_key 保证唯一, 见 memtable.h）
    void insert(std::string_view key, std::string_view value) {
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

    // 精确匹配（教学演示用；MemTable 的版本查找走 find_ge）
    bool get(std::string_view key, std::string_view* out) const {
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

    // 找第一个 key' >= key 的节点 —— MemTable 版本查找的地基：
    // 沉底后 p->next[0] 即"第一个不小于 target 的条目"
    bool find_ge(std::string_view key, std::string_view* found_key,
                 std::string_view* found_val) const {
        Node* p = head_;
        for (int i = cur_height_ - 1; i >= 0; --i) {
            while (p->next[i] != nullptr && p->next[i]->key < key) {
                p = p->next[i];
            }
        }
        Node* cand = p->next[0];
        if (cand == nullptr) return false;
        *found_key = cand->key;
        *found_val = cand->value;
        return true;
    }

    template <typename F>
    void for_each(F&& visit) const {
        for (Node* p = head_->next[0]; p != nullptr; p = p->next[0]) {
            visit(p->key, p->value);
        }
    }

    int current_height() const { return cur_height_; }
    size_t approx_size() const { return size_; }
    size_t memory_usage() const { return arena_->memory_usage(); }
    size_t block_count() const { return arena_->block_count(); }

private:
    struct Node {
        std::string_view key;     // 视图: 指向 arena 内 entry 的 internal_key
        std::string_view value;   // 视图: 指向 arena 内 entry 的 value
        Node** next;
    };

    Node* new_node(std::string_view key, std::string_view value, int height) {
        const size_t next_off =
            (sizeof(Node) + Arena::kAlign - 1) & ~(Arena::kAlign - 1);
        char* mem = arena_->allocate(next_off + sizeof(Node*) * height);
        Node* n = new (mem) Node{key, value, nullptr};   // placement new, 视图无析构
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

    Arena* arena_;     // 外部持有（MemTable）
    Node* head_;
    int cur_height_;
    size_t size_ = 0;
    std::mt19937_64 rng_;
};
