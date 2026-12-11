#ifndef BST_H
#define BST_H

#include <string>
#include <sys/types.h>
#include <vector>

namespace bst {

struct Node {
    int id;
    pid_t pid;
    std::string endpoint;
    Node *left = nullptr;
    Node *right = nullptr;
};

inline Node *find(Node *root, int id) {
    while (root) {
        if (id == root->id) return root;
        root = (id < root->id) ? root->left : root->right;
    }
    return nullptr;
}

inline Node *find_parent_for_insert(Node *root, int id) {
    Node *cur = root;
    while (cur) {
        if (id < cur->id) {
            if (!cur->left) return cur;
            cur = cur->left;
        } else {
            if (!cur->right) return cur;
            cur = cur->right;
        }
    }
    return nullptr;
}

inline Node *find_with_parent(Node *root, int id, Node *&parent) {
    parent = nullptr;
    while (root) {
        if (id == root->id) return root;
        parent = root;
        root = (id < root->id) ? root->left : root->right;
    }
    return nullptr;
}

inline Node *find_min_with_parent(Node *sub, Node *sub_parent, Node *&min_parent) {
    min_parent = sub_parent;
    while (sub && sub->left) {
        min_parent = sub;
        sub = sub->left;
    }
    return sub;
}

inline void insert(Node *&root, int id, pid_t pid, const std::string &ep) {
    Node *node = new Node{id, pid, ep, nullptr, nullptr};
    if (!root) {
        root = node;
        return;
    }
    Node *p = find_parent_for_insert(root, id);
    if (id < p->id) p->left = node;
    else p->right = node;
}

inline void collect_ids(Node *root, std::vector<int> &ids) {
    if (!root) return;
    collect_ids(root->left, ids);
    ids.push_back(root->id);
    collect_ids(root->right, ids);
}

inline void free_tree(Node *root) {
    if (!root) return;
    free_tree(root->left);
    free_tree(root->right);
    delete root;
}

}

#endif
