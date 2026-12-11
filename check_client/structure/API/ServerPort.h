//
// Created by Admin on 09.11.2026.
//

#ifndef AWS_HACKATHAN_SERVERPORT_H
#define AWS_HACKATHAN_SERVERPORT_H

/*
 * We use this Socket to communicate with the main server.py
 * Why not a simple Library- c++ as py subprocess?
 *-> We will send a lot of requests to refresh the website server status and catch every error right away
 */

#include <cstdint>
#include <string>

class ServerPort {
private:
    // status val
    int socket_fd;
    int client_fd;
    //custom val
    int port;
    int request_type;
    std::string buffer;

public:
    ServerPort(int port);
    ~ServerPort();

    int Listener();
    void respond(bool success, int return_code = 0, const std::string& error = {});

    //getter && setter
    const std::string& get_buffer() const;
    int get_port() const;
};



#endif //AWS_HACKATHAN_SERVERPORT_H
