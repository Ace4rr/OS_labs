#include "common.h"

#include <cstdlib>
#include <map>
#include <sstream>
#include <string>
#include <vector>

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: worker <id> <pipe_fd>\n");
        return 1;
    }
    int my_id = std::stoi(argv[1]);
    int pipe_fd = std::stoi(argv[2]);

    void *ctx = zmq_ctx_new();
    if (!ctx) {
        std::fprintf(stderr, "zmq_ctx_new failed\n");
        close(pipe_fd);
        return 1;
    }

    std::string my_ep;
    void *parent_sock = make_dealer_bind(ctx, my_ep);
    if (!parent_sock) {
        close(pipe_fd);
        zmq_ctx_term(ctx);
        return 1;
    }

    std::string line = my_ep + "\n";
    ssize_t wr = write(pipe_fd, line.data(), line.size());
    (void)wr;
    close(pipe_fd);

    std::map<std::string, long long> store;
    void *left_sock = nullptr;
    void *right_sock = nullptr;

    auto route_down = [&](int target, const std::string &msg, long long req_id) {
        void *dest = (target < my_id) ? left_sock : right_sock;
        if (dest) {
            zmq_send_str(dest, msg);
        } else {
            zmq_send_str(parent_sock,
                         std::to_string(req_id) + " ERR_NOT_FOUND " + std::to_string(target));
        }
    };

    bool running = true;
    while (running) {
        reap_zombies();

        std::vector<zmq_pollitem_t> items;
        items.push_back({parent_sock, 0, ZMQ_POLLIN, 0});
        if (left_sock) items.push_back({left_sock, 0, ZMQ_POLLIN, 0});
        if (right_sock) items.push_back({right_sock, 0, ZMQ_POLLIN, 0});

        int rc = zmq_poll(items.data(), static_cast<int>(items.size()), 50);
        if (rc < 0) {
            if (errno == EINTR) continue;
            break;
        }

        if (left_sock) {
            std::string msg;
            while (zmq_recv_str(left_sock, msg)) {
                zmq_send_str(parent_sock, msg);
            }
        }
        if (right_sock) {
            std::string msg;
            while (zmq_recv_str(right_sock, msg)) {
                zmq_send_str(parent_sock, msg);
            }
        }

        std::string msg;
        while (zmq_recv_str(parent_sock, msg)) {
            std::istringstream iss(msg);
            long long req_id = 0;
            std::string cmd;
            if (!(iss >> req_id >> cmd)) continue;

            if (cmd == "EXEC_SET") {
                int target = 0;
                std::string key;
                long long val = 0;
                if (iss >> target >> key >> val) {
                    if (target == my_id) {
                        store[key] = val;
                        zmq_send_str(parent_sock,
                                     std::to_string(req_id) + " OK_EXEC " + std::to_string(my_id));
                    } else {
                        route_down(target, msg, req_id);
                    }
                }
            } else if (cmd == "EXEC_GET") {
                int target = 0;
                std::string key;
                if (iss >> target >> key) {
                    if (target == my_id) {
                        auto it = store.find(key);
                        if (it != store.end()) {
                            zmq_send_str(parent_sock,
                                         std::to_string(req_id) + " OK_EXEC_VAL " +
                                             std::to_string(my_id) + " " +
                                             std::to_string(it->second));
                        } else {
                            zmq_send_str(parent_sock,
                                         std::to_string(req_id) + " OK_EXEC_NF " +
                                             std::to_string(my_id) + " " + key);
                        }
                    } else {
                        route_down(target, msg, req_id);
                    }
                }
            } else if (cmd == "CREATE") {
                int parent_id = 0, new_id = 0;
                if (iss >> parent_id >> new_id) {
                    if (parent_id == my_id) {
                        pid_t cpid = 0;
                        std::string cep;
                        if (!spawn_worker(new_id, cpid, cep)) {
                            zmq_send_str(parent_sock,
                                         std::to_string(req_id) + " ERR_CREATE spawn_failed");
                            continue;
                        }
                        void *csock = make_dealer_connect(ctx, cep);
                        if (!csock) {
                            kill(cpid, SIGKILL);
                            waitpid(cpid, nullptr, 0);
                            zmq_send_str(parent_sock,
                                         std::to_string(req_id) + " ERR_CREATE connect_failed");
                            continue;
                        }
                        if (new_id < my_id) left_sock = csock;
                        else right_sock = csock;
                        zmq_send_str(parent_sock,
                                     std::to_string(req_id) + " OK_CREATE " +
                                         std::to_string(cpid) + " " + cep);
                    } else {
                        route_down(parent_id, msg, req_id);
                    }
                }
            } else if (cmd == "PING") {
                zmq_send_str(parent_sock,
                             std::to_string(req_id) + " PONG " + std::to_string(my_id));
                if (left_sock) zmq_send_str(left_sock, msg);
                if (right_sock) zmq_send_str(right_sock, msg);
            } else if (cmd == "PING_ONE") {
                int target = 0;
                if (iss >> target) {
                    if (target == my_id) {
                        zmq_send_str(parent_sock,
                                     std::to_string(req_id) + " PONG " + std::to_string(my_id));
                    } else {
                        route_down(target, msg, req_id);
                    }
                }
            } else if (cmd == "RELINK") {
                int target = 0;
                std::string side, ep;
                if (iss >> target >> side >> ep) {
                    if (target == my_id) {
                        void *&slot = (side == "L") ? left_sock : right_sock;
                        if (slot) {
                            zmq_close(slot);
                            slot = nullptr;
                        }
                        if (ep != "NONE") {
                            slot = make_dealer_connect(ctx, ep);
                            if (!slot) {
                                zmq_send_str(parent_sock,
                                             std::to_string(req_id) + " ERR_RELINK");
                                continue;
                            }
                        }
                        zmq_send_str(parent_sock, std::to_string(req_id) + " OK_RELINK");
                    } else {
                        route_down(target, msg, req_id);
                    }
                }
            } else if (cmd == "DIE") {
                int target = 0;
                if (iss >> target) {
                    if (target == my_id) {
                        if (left_sock) {
                            zmq_close(left_sock);
                            left_sock = nullptr;
                        }
                        if (right_sock) {
                            zmq_close(right_sock);
                            right_sock = nullptr;
                        }
                        set_linger(parent_sock, 200);
                        zmq_send_str(parent_sock, std::to_string(req_id) + " OK_DIE", 0);
                        running = false;
                        break;
                    } else {
                        route_down(target, msg, req_id);
                    }
                }
            } else if (cmd == "SHUTDOWN") {
                if (left_sock) {
                    set_linger(left_sock, 50);
                    zmq_send_str(left_sock, msg);
                    zmq_close(left_sock);
                    left_sock = nullptr;
                }
                if (right_sock) {
                    set_linger(right_sock, 50);
                    zmq_send_str(right_sock, msg);
                    zmq_close(right_sock);
                    right_sock = nullptr;
                }
                running = false;
                break;
            }
        }
    }

    if (left_sock) zmq_close(left_sock);
    if (right_sock) zmq_close(right_sock);
    if (parent_sock) zmq_close(parent_sock);
    zmq_ctx_term(ctx);
    reap_zombies();
    return 0;
}
