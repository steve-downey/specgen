// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// The link-walk check under its options: a marker and an implements kind of
// the project's own, and the project's own suggestion in the finding.
struct Node {
    Node* next;
    int   value;
};

int implemented(Node* head) {
    int total = 0;
    // raw: primitive nodes, the range itself
    for (Node* n = head; n; n = n->next)
        total += n->value;
    return total;
}

int default_marker(Node* head) {
    int total = 0;
    // substrate generic algorithm: implements nodes, not this project's marker
    for (Node* n = head; n; n = n->next)
        total += n->value;
    return total;
}
