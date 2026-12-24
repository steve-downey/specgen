// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The link-walk check: loops that follow a link from node to node, and loops
// that look like it and are not.
struct Node {
    Node* next;
    int   value;
    Node* parent() const;
};
Node* up(const Node* n);
template <class T>
T* as(T* p);

namespace std {
template <class T>
T* next(T* p);
template <class F, class T>
T* invoke(F f, T* p);
} // namespace std

// Walks: each is reported.
int sum_for(Node* head) {
    int total = 0;
    for (Node* n = head; n != nullptr; n = n->next)
        total += n->value;
    return total;
}

int depth_while(const Node* n) {
    int depth = 0;
    while (n) {
        ++depth;
        n = n->parent();
    }
    return depth;
}

bool any_while_and(const Node* n, int value) {
    while (n && n->value != value)
        n = up(n);
    return n != nullptr;
}

const Node* last_do(const Node* n) {
    const Node* last = nullptr;
    do {
        last = n;
        n    = as(n->next);
    } while (n != 0);
    return last;
}

int sum_marked_other(Node* head) {
    int total = 0;
    // substrate generic algorithm: tree walk a kind is not an exemption
    for (Node* n = head; n; n = n->next)
        total += n->value;
    return total;
}

const Node* through_invoke(const Node* n, const Node* (*step)(const Node*)) {
    const Node* last = n;
    for (; n; n = std::invoke(step, n))
        last = n;
    return last;
}

// Not walks.
int implemented(Node* head) {
    int total = 0;
    // substrate generic algorithm: implements nodes, the range itself
    for (Node* n = head; n; n = n->next)
        total += n->value;
    return total;
}

int cursor(const char* p) {
    int length = 0;
    while (*p != 0) {
        ++length;
        p = p + 1;
    }
    return length;
}


int std_step(const char* p) {
    int length = 0;
    while (p) {
        ++length;
        p = std::next(p);
    }
    return length;
}

int unrelated(Node* head, Node* other) {
    int total = 0;
    for (Node* n = head; n; n = other)
        total += n->value;
    return total;
}

int counted(int n) {
    int total = 0;
    for (int i = 0; i != 0 && i < n; ++i)
        total += i;
    return total;
}
