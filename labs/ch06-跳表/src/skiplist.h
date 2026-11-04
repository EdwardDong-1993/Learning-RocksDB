// skiplist.h —— 第 6 章实战：跳表（MemTable 的骨架）
//
// 设计约定（对照 LevelDB 简化）：
//   - KV 暂定 string→string，后续 MemTable 章节再泛化
//   - 层数概率 p = 1/2（抛硬币直觉）；LevelDB 用 1/4，第八节对照讲差异
//   - 上限 16 层：2^16 = 65536，教学量级够用；LevelDB 12 层配 1/4 概率
//   - 暂不支持删除——MemTable 的"删除"是插入墓碑（ch20 伏笔）
//   - 暂不加锁不加 atomic——并发版是 ch09 MemTable 集成时的升级点

#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

class SkipList {
public:
    static constexpr int kMaxHeight = 16;

    SkipList() : head_(new Node("", "", kMaxHeight)), cur_height_(1), rng_(0xdeadbeef) {}

    ~SkipList() {
        Node* p = head_->next[0];
        while (p != nullptr) {
            Node* nxt = p->next[0];
            delete p;
            p = nxt;
        }
        delete head_;
    }

    // 教学版：先不做禁拷贝的完备工程化，但至少防止误拷贝（ch03 的教训）
    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;

    // 插入。不去重：同 key 会插入第二个节点，且排在旧节点之前
    // （get 命中最新值，旧节点滞留成垃圾；for_each 会看到两个同 key 节点）。
    // 这是"无版本号"的简化——LevelDB 的 Insert 契约是"调用方保证无重复"，
    // 正式 MemTable 用 (key, sequence) 组合键让重复在架构上不可能，ch09 升级。
    void insert(const std::string& key, const std::string& value) {
        // 1. 从最高层贪心下降，记录每层的前驱
        Node* update[kMaxHeight];
        Node* p = head_;
        for (int i = cur_height_ - 1; i >= 0; --i) {
            while (p->next[i] != nullptr && p->next[i]->key < key) {
                p = p->next[i];
            }
            update[i] = p;
        }

        // 2. 抛硬币决定层高
        int height = random_height();

        // 3. 超过现有层高，多出来的层前驱都是 head
        if (height > cur_height_) {
            for (int i = cur_height_; i < height; ++i) {
                update[i] = head_;
            }
            cur_height_ = height;
        }

        // 4. 逐层接线（从高到低无所谓，指针互不干扰）
        Node* node = new Node(key, value, height);
        for (int i = 0; i < height; ++i) {
            node->next[i] = update[i]->next[i];
            update[i]->next[i] = node;
        }
        ++size_;
    }

    bool get(const std::string& key, std::string* out) const {
        // 贪心下降：本层走不动了就下沉一层
        Node* p = head_;
        for (int i = cur_height_ - 1; i >= 0; --i) {
            while (p->next[i] != nullptr && p->next[i]->key < key) {
                p = p->next[i];
            }
        }
        Node* cand = p->next[0];          // 走完第 0 层的最后一个前驱
        if (cand != nullptr && cand->key == key) {
            *out = cand->value;
            return true;
        }
        return false;
    }

    // 有序遍历：第 0 层就是一条有序链表——这就是刷盘时按序输出的基础
    template <typename F>
    void for_each(F&& visit) const {
        for (Node* p = head_->next[0]; p != nullptr; p = p->next[0]) {
            visit(p->key, p->value);
        }
    }

    int current_height() const { return cur_height_; }
    size_t approx_size() const { return size_; }

    // 统计各层节点数（验证抛硬币的期望分布用）
    void level_counts(std::vector<size_t>* out) const {
        out->assign(static_cast<size_t>(cur_height_), 0);
        for (int i = 0; i < cur_height_; ++i) {
            size_t cnt = 0;
            for (Node* p = head_->next[i]; p != nullptr; p = p->next[i]) {
                ++cnt;
            }
            (*out)[static_cast<size_t>(i)] = cnt;
        }
    }

private:
    struct Node {
        std::string key;
        std::string value;
        Node** next;   // 变长指针数组，长度 = 本节点层高

        Node(const std::string& k, const std::string& v, int h) : key(k), value(v) {
            next = new Node*[h];
            for (int i = 0; i < h; ++i) next[i] = nullptr;
        }
        ~Node() { delete[] next; }
    };

    // 抛硬币：连续正面层数 +1，第一次反面停。p = 1/2
    int random_height() {
        int h = 1;
        while (h < kMaxHeight && (rng_() & 1) == 1) {
            ++h;
        }
        return h;
    }

    Node* head_;      // 哨兵：空 key，永远排在最前
    int cur_height_;  // 当前实际最高层
    size_t size_ = 0;
    std::mt19937_64 rng_;
};
