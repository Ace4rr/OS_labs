#include "bst.h"
#include "common.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using SteadyClock = std::chrono::steady_clock;

enum class ActionType {
    SEND,
    CONNECT_ROOT,
    DISCONNECT_ROOT,
    STOP
};

struct Action {
    ActionType type;
    std::string payload;
    std::promise<void> *done = nullptr;
};

struct PendingExec {
    int target_id;
    SteadyClock::time_point deadline;
};

struct SharedState {
    std::mutex q_mtx;
    std::queue<Action> out_q;

    std::mutex state_mtx;
    std::condition_variable sync_cv;
    bool sync_active = false;
    long long sync_req_id = 0;
    bool sync_multi = false;
    size_t sync_expected = 0;
    bool sync_done = false;
    std::vector<std::string> sync_replies;

    std::map<long long, PendingExec> pending_execs;
    std::mutex print_mtx;
};

static bool is_valid_name(const std::string &s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!std::isalnum(c)) return false;
    }
    return true;
}

static bool parse_ll(const std::string &s, long long &out) {
    if (s.empty()) return false;
    errno = 0;
    char *end = nullptr;
    long long v = std::strtoll(s.c_str(), &end, 10);
    if (errno == ERANGE || end == s.c_str() || *end != '\0') return false;
    out = v;
    return true;
}

static bool parse_int(const std::string &s, int &out) {
    long long v = 0;
    if (!parse_ll(s, v) || v < -2147483648LL || v > 2147483647LL) return false;
    out = static_cast<int>(v);
    return true;
}

static void print_line(SharedState &st, const std::string &line) {
    std::lock_guard<std::mutex> lk(st.print_mtx);
    std::printf("%s\n", line.c_str());
    std::fflush(stdout);
}

static void handle_exec_reply(SharedState &st, int target_id, const std::string &msg) {
    std::istringstream iss(msg);
    long long req_id = 0;
    std::string tag;
    if (!(iss >> req_id >> tag)) return;

    if (tag == "OK_EXEC") {
        int id = 0;
        if (iss >> id) print_line(st, "Ok:" + std::to_string(id));
    } else if (tag == "OK_EXEC_VAL") {
        int id = 0;
        long long val = 0;
        if (iss >> id >> val) {
            print_line(st, "Ok:" + std::to_string(id) + ": " + std::to_string(val));
        }
    } else if (tag == "OK_EXEC_NF") {
        int id = 0;
        std::string key;
        if (iss >> id >> key) {
            print_line(st, "Ok:" + std::to_string(id) + ": '" + key + "' not found");
        }
    } else if (tag == "ERR_NOT_FOUND") {
        print_line(st, "Error:" + std::to_string(target_id) + ": Not found");
    } else {
        print_line(st, "Error:" + std::to_string(target_id) + ": Node is unavailable");
    }
}

static void io_loop(void *ctx, SharedState *st, std::mutex *ready_mtx,
                    std::condition_variable *ready_cv, bool *ready) {
    void *wake_rx = zmq_socket(ctx, ZMQ_PAIR);
    if (!wake_rx) {
        std::fprintf(stderr, "zmq_socket(wake_rx): %s\n", zmq_strerror(errno));
        return;
    }
    set_linger(wake_rx, 0);
    if (zmq_bind(wake_rx, "inproc://wake") != 0) {
        std::fprintf(stderr, "zmq_bind(wake_rx): %s\n", zmq_strerror(errno));
        zmq_close(wake_rx);
        return;
    }
    {
        std::lock_guard<std::mutex> lk(*ready_mtx);
        *ready = true;
    }
    ready_cv->notify_one();

    void *root_sock = nullptr;
    bool running = true;

    while (running) {
        std::vector<zmq_pollitem_t> items;
        items.push_back({wake_rx, 0, ZMQ_POLLIN, 0});
        if (root_sock) items.push_back({root_sock, 0, ZMQ_POLLIN, 0});

        int rc = zmq_poll(items.data(), static_cast<int>(items.size()), 25);
        if (rc < 0 && errno != EINTR) break;

        std::string wake_msg;
        while (zmq_recv_str(wake_rx, wake_msg)) {}

        while (true) {
            Action act;
            {
                std::lock_guard<std::mutex> lk(st->q_mtx);
                if (st->out_q.empty()) break;
                act = std::move(st->out_q.front());
                st->out_q.pop();
            }
            if (act.type == ActionType::STOP) {
                running = false;
                if (act.done) act.done->set_value();
                break;
            } else if (act.type == ActionType::CONNECT_ROOT) {
                if (root_sock) {
                    zmq_close(root_sock);
                    root_sock = nullptr;
                }
                root_sock = make_dealer_connect(ctx, act.payload);
                if (act.done) act.done->set_value();
            } else if (act.type == ActionType::DISCONNECT_ROOT) {
                if (root_sock) {
                    zmq_close(root_sock);
                    root_sock = nullptr;
                }
                if (act.done) act.done->set_value();
            } else if (act.type == ActionType::SEND) {
                if (root_sock) zmq_send_str(root_sock, act.payload);
            }
        }

        if (root_sock) {
            std::string msg;
            while (zmq_recv_str(root_sock, msg)) {
                std::istringstream iss(msg);
                long long req_id = 0;
                if (!(iss >> req_id)) continue;

                bool is_sync = false;
                bool is_exec = false;
                int exec_target = 0;
                {
                    std::lock_guard<std::mutex> lk(st->state_mtx);
                    if (st->sync_active && req_id == st->sync_req_id) {
                        st->sync_replies.push_back(msg);
                        if (!st->sync_multi || st->sync_replies.size() >= st->sync_expected) {
                            st->sync_done = true;
                            st->sync_cv.notify_one();
                        }
                        is_sync = true;
                    } else {
                        auto it = st->pending_execs.find(req_id);
                        if (it != st->pending_execs.end()) {
                            exec_target = it->second.target_id;
                            st->pending_execs.erase(it);
                            is_exec = true;
                        }
                    }
                }
                if (!is_sync && is_exec) handle_exec_reply(*st, exec_target, msg);
            }
        }

        std::vector<int> expired;
        auto now = SteadyClock::now();
        {
            std::lock_guard<std::mutex> lk(st->state_mtx);
            for (auto it = st->pending_execs.begin(); it != st->pending_execs.end();) {
                if (now >= it->second.deadline) {
                    expired.push_back(it->second.target_id);
                    it = st->pending_execs.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (int tid : expired) {
            print_line(*st, "Error:" + std::to_string(tid) + ": Node is unavailable");
        }
    }

    if (root_sock) zmq_close(root_sock);
    zmq_close(wake_rx);
}

static void enqueue_action(SharedState &st, void *wake_tx, Action act) {
    {
        std::lock_guard<std::mutex> lk(st.q_mtx);
        st.out_q.push(std::move(act));
    }
    if (wake_tx) zmq_send_str(wake_tx, "W");
}

static void enqueue_blocking(SharedState &st, void *wake_tx, ActionType type,
                             const std::string &payload = "") {
    std::promise<void> prom;
    auto fut = prom.get_future();
    enqueue_action(st, wake_tx, Action{type, payload, &prom});
    fut.wait();
}

static std::vector<std::string> send_sync(SharedState &st, void *wake_tx, long long req_id,
                                          const std::string &payload, int timeout_ms,
                                          bool multi = false, size_t expected = 1) {
    auto deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
    {
        std::lock_guard<std::mutex> lk(st.state_mtx);
        st.sync_active = true;
        st.sync_req_id = req_id;
        st.sync_multi = multi;
        st.sync_expected = expected;
        st.sync_done = false;
        st.sync_replies.clear();
    }
    enqueue_action(st, wake_tx, Action{ActionType::SEND, payload, nullptr});

    std::vector<std::string> res;
    {
        std::unique_lock<std::mutex> lk(st.state_mtx);
        st.sync_cv.wait_until(lk, deadline, [&] { return st.sync_done; });
        res = std::move(st.sync_replies);
        st.sync_active = false;
    }
    return res;
}

static bool check_alive(SharedState &st, void *wake_tx, std::atomic<long long> &next_id, int id) {
    long long req = next_id++;
    std::string msg = std::to_string(req) + " PING_ONE " + std::to_string(id);
    auto replies = send_sync(st, wake_tx, req, msg, 500);
    if (replies.empty()) return false;
    std::istringstream iss(replies[0]);
    long long rid = 0;
    std::string tag;
    int pid_id = 0;
    return (iss >> rid >> tag >> pid_id) && tag == "PONG" && pid_id == id;
}

static bool send_relink(SharedState &st, void *wake_tx, std::atomic<long long> &next_id,
                        int target, const std::string &side, const std::string &ep) {
    long long req = next_id++;
    std::string msg = std::to_string(req) + " RELINK " + std::to_string(target) + " " + side + " " + ep;
    auto replies = send_sync(st, wake_tx, req, msg, 1000);
    if (replies.empty()) return false;
    std::istringstream iss(replies[0]);
    long long rid = 0;
    std::string tag;
    return (iss >> rid >> tag) && tag == "OK_RELINK";
}

static bool send_die(SharedState &st, void *wake_tx, std::atomic<long long> &next_id, int target) {
    long long req = next_id++;
    std::string msg = std::to_string(req) + " DIE " + std::to_string(target);
    auto replies = send_sync(st, wake_tx, req, msg, 1000);
    if (replies.empty()) return false;
    std::istringstream iss(replies[0]);
    long long rid = 0;
    std::string tag;
    return (iss >> rid >> tag) && tag == "OK_DIE";
}

int main() {
    void *ctx = zmq_ctx_new();
    if (!ctx) {
        std::fprintf(stderr, "zmq_ctx_new failed\n");
        return 1;
    }

    SharedState st;
    std::mutex ready_mtx;
    std::condition_variable ready_cv;
    bool ready = false;

    std::thread io_thread(io_loop, ctx, &st, &ready_mtx, &ready_cv, &ready);
    {
        std::unique_lock<std::mutex> lk(ready_mtx);
        ready_cv.wait(lk, [&] { return ready; });
    }

    void *wake_tx = zmq_socket(ctx, ZMQ_PAIR);
    if (!wake_tx || zmq_connect(wake_tx, "inproc://wake") != 0) {
        std::fprintf(stderr, "zmq_connect(wake_tx): %s\n", zmq_strerror(errno));
        if (wake_tx) zmq_close(wake_tx);
        enqueue_blocking(st, nullptr, ActionType::STOP);
        io_thread.join();
        zmq_ctx_term(ctx);
        return 1;
    }
    set_linger(wake_tx, 0);

    bst::Node *root = nullptr;
    std::atomic<long long> next_req_id{1};

    std::string line;
    while (std::getline(std::cin, line)) {
        reap_zombies();
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        if (cmd == "exit") {
            break;
        } else if (cmd == "create") {
            std::string s_id, s_parent, extra;
            int id = 0;
            if (!(iss >> s_id) || !parse_int(s_id, id)) {
                print_line(st, "Error: Invalid node id");
                continue;
            }
            if (iss >> s_parent) {
                int dummy = 0;
                if (!parse_int(s_parent, dummy) || (iss >> extra)) {
                    print_line(st, "Error: Invalid arguments");
                    continue;
                }
            }
            if (bst::find(root, id)) {
                print_line(st, "Error: Already exists");
                continue;
            }
            if (!root) {
                pid_t pid = 0;
                std::string ep;
                if (!spawn_worker(id, pid, ep)) {
                    print_line(st, "Error: Failed to spawn worker");
                    continue;
                }
                enqueue_blocking(st, wake_tx, ActionType::CONNECT_ROOT, ep);
                bst::insert(root, id, pid, ep);
                print_line(st, "Ok: " + std::to_string(pid));
            } else {
                bst::Node *p = bst::find_parent_for_insert(root, id);
                long long req = next_req_id++;
                std::string msg = std::to_string(req) + " CREATE " +
                                  std::to_string(p->id) + " " + std::to_string(id);
                auto replies = send_sync(st, wake_tx, req, msg, 1500);
                if (replies.empty()) {
                    print_line(st, "Error: Parent is unavailable");
                    continue;
                }
                std::istringstream riss(replies[0]);
                long long rid = 0;
                std::string tag;
                riss >> rid >> tag;
                if (tag == "OK_CREATE") {
                    long long cpid = 0;
                    std::string cep;
                    if (riss >> cpid >> cep) {
                        bst::insert(root, id, static_cast<pid_t>(cpid), cep);
                        print_line(st, "Ok: " + std::to_string(cpid));
                    } else {
                        print_line(st, "Error: Malformed reply");
                    }
                } else if (tag == "ERR_CREATE") {
                    std::string reason;
                    riss >> reason;
                    print_line(st, "Error: " + (reason.empty() ? "Create failed" : reason));
                } else {
                    print_line(st, "Error: Parent is unavailable");
                }
            }
        } else if (cmd == "remove") {
            std::string s_id, extra;
            int id = 0;
            if (!(iss >> s_id) || !parse_int(s_id, id) || (iss >> extra)) {
                print_line(st, "Error: Invalid node id");
                continue;
            }
            bst::Node *parent = nullptr;
            bst::Node *x = bst::find_with_parent(root, id, parent);
            if (!x) {
                print_line(st, "Error: Not found");
                continue;
            }
            if (!check_alive(st, wake_tx, next_req_id, id)) {
                print_line(st, "Error: Node is unavailable");
                continue;
            }
            if (!x->left && !x->right) {
                if (!send_die(st, wake_tx, next_req_id, x->id)) {
                    print_line(st, "Error: Node is unavailable");
                    continue;
                }
                if (parent) {
                    std::string side = (parent->left == x) ? "L" : "R";
                    send_relink(st, wake_tx, next_req_id, parent->id, side, "NONE");
                    if (parent->left == x) parent->left = nullptr;
                    else parent->right = nullptr;
                } else {
                    enqueue_blocking(st, wake_tx, ActionType::DISCONNECT_ROOT);
                    root = nullptr;
                }
                delete x;
                reap_zombies();
                print_line(st, "Ok");
            } else if (!x->left || !x->right) {
                bst::Node *c = x->left ? x->left : x->right;
                if (!send_die(st, wake_tx, next_req_id, x->id)) {
                    print_line(st, "Error: Node is unavailable");
                    continue;
                }
                if (parent) {
                    std::string side = (parent->left == x) ? "L" : "R";
                    send_relink(st, wake_tx, next_req_id, parent->id, side, c->endpoint);
                    if (parent->left == x) parent->left = c;
                    else parent->right = c;
                } else {
                    enqueue_blocking(st, wake_tx, ActionType::CONNECT_ROOT, c->endpoint);
                    root = c;
                }
                delete x;
                reap_zombies();
                print_line(st, "Ok");
            } else {
                bst::Node *sp = nullptr;
                bst::Node *s = bst::find_min_with_parent(x->right, x, sp);
                if (!check_alive(st, wake_tx, next_req_id, s->id)) {
                    print_line(st, "Error: Node is unavailable");
                    continue;
                }
                if (sp != x) {
                    std::string rep = s->right ? s->right->endpoint : "NONE";
                    send_relink(st, wake_tx, next_req_id, sp->id, "L", rep);
                }
                send_die(st, wake_tx, next_req_id, x->id);
                if (parent) {
                    std::string side = (parent->left == x) ? "L" : "R";
                    send_relink(st, wake_tx, next_req_id, parent->id, side, s->endpoint);
                    if (parent->left == x) parent->left = s;
                    else parent->right = s;
                } else {
                    enqueue_blocking(st, wake_tx, ActionType::CONNECT_ROOT, s->endpoint);
                    root = s;
                }
                send_relink(st, wake_tx, next_req_id, s->id, "L", x->left->endpoint);
                if (sp != x) {
                    send_relink(st, wake_tx, next_req_id, s->id, "R", x->right->endpoint);
                    sp->left = s->right;
                    s->right = x->right;
                }
                s->left = x->left;
                delete x;
                reap_zombies();
                print_line(st, "Ok");
            }
        } else if (cmd == "exec") {
            std::string s_id, name, s_val, extra;
            int id = 0;
            if (!(iss >> s_id >> name) || !parse_int(s_id, id) || !is_valid_name(name)) {
                print_line(st, "Error: Invalid exec arguments");
                continue;
            }
            bool is_set = false;
            long long val = 0;
            if (iss >> s_val) {
                if (!parse_ll(s_val, val) || (iss >> extra)) {
                    print_line(st, "Error:" + std::to_string(id) + ": Invalid value");
                    continue;
                }
                is_set = true;
            }
            if (!bst::find(root, id)) {
                print_line(st, "Error:" + std::to_string(id) + ": Not found");
                continue;
            }
            long long req = next_req_id++;
            std::string msg;
            if (is_set) {
                msg = std::to_string(req) + " EXEC_SET " + std::to_string(id) + " " +
                      name + " " + std::to_string(val);
            } else {
                msg = std::to_string(req) + " EXEC_GET " + std::to_string(id) + " " + name;
            }
            {
                std::lock_guard<std::mutex> lk(st.state_mtx);
                st.pending_execs[req] = PendingExec{id, SteadyClock::now() + std::chrono::milliseconds(1500)};
            }
            enqueue_action(st, wake_tx, Action{ActionType::SEND, msg, nullptr});
        } else if (cmd == "pingall") {
            std::vector<int> all_ids;
            bst::collect_ids(root, all_ids);
            if (all_ids.empty()) {
                print_line(st, "Ok: -1");
                continue;
            }
            long long req = next_req_id++;
            auto replies = send_sync(st, wake_tx, req, std::to_string(req) + " PING",
                                     500, true, all_ids.size());
            std::set<int> alive;
            for (const auto &r : replies) {
                std::istringstream riss(r);
                long long rid = 0;
                std::string tag;
                int nid = 0;
                if ((riss >> rid >> tag >> nid) && tag == "PONG") {
                    alive.insert(nid);
                }
            }
            std::string missing;
            for (int nid : all_ids) {
                if (alive.find(nid) == alive.end()) {
                    if (!missing.empty()) missing += ";";
                    missing += std::to_string(nid);
                }
            }
            print_line(st, "Ok: " + (missing.empty() ? "-1" : missing));
        } else {
            print_line(st, "Error: Unknown command");
        }
    }

    if (root) {
        enqueue_action(st, wake_tx, Action{ActionType::SEND, "0 SHUTDOWN", nullptr});
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    enqueue_blocking(st, wake_tx, ActionType::STOP);
    io_thread.join();

    zmq_close(wake_tx);
    zmq_ctx_term(ctx);
    bst::free_tree(root);
    reap_zombies();
    return 0;
}
