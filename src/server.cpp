#include <iostream>
#include <string>
#include <cstring>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <fstream>
#include <iomanip>
#include <zlib.h>

std::string base_directory = ".";

inline bool is_file_exists(const std::string& name)
{
    struct stat buffer;
    return (stat(name.c_str(), &buffer) == 0);
}

std::string compress_to_gzip(const std::string& str, int level = Z_BEST_COMPRESSION)
{
    z_stream zs;
    memset(&zs, 0, sizeof(zs));

    if (deflateInit2(&zs, level, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        throw(std::runtime_error("deflateInit2 failed while compressing."));

    zs.next_in = (Bytef*)str.data();
    zs.avail_in = str.size();

    int ret;
    char outbuffer[32768];
    std::string outstring;

    do 
    {
        zs.next_out = reinterpret_cast<Bytef*>(outbuffer);
        zs.avail_out = sizeof(outbuffer);

        ret = deflate(&zs, Z_FINISH);

        if (outstring.size() < zs.total_out) 
        {
            outstring.append(outbuffer, zs.total_out - outstring.size());
        }
    } 
    while (ret == Z_OK);

    deflateEnd(&zs);

    if (ret != Z_STREAM_END) 
    {
        throw(std::runtime_error("Exception during zlib compression: " + std::to_string(ret)));
    }

    return outstring;
}

void handle_client(int client_accept) 
{
    char buffer[2048];
    ssize_t client_request = recv(client_accept, buffer, sizeof(buffer) - 1, 0);

    if (client_request < 0)
    {
        std::cerr << "recv failed\n";
        close(client_accept);
        return;
    }

    buffer[client_request] = '\0';

    std::string request(buffer, client_request);
    std::istringstream iss(request);

    std::string method, path, version;
    iss >> method >> path >> version;

    std::string message;
    if (method == "GET" && path == "/")
        message = "HTTP/1.1 200 OK\r\n\r\n";
    else if (method == "GET" && path.substr(1, 4) == "echo") 
    {
        size_t pos = request.find("Accept-Encoding: ");

        if (pos == std::string::npos) 
        {
            message = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(path.substr(5).size() - 1) + "\r\n\r\n" + path.substr(6);
        }
        else 
        {
            std::string accept_encoding_body = request.substr(pos + 17);
            
            if (accept_encoding_body.find("gzip") != std::string::npos) 
            {
                std::string compressed_body = compress_to_gzip(path.substr(6));
                message = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Encoding: gzip\r\nContent-Length: " + std::to_string(compressed_body.size()) + "\r\n\r\n" + compressed_body;
            }
            else 
            {
                message = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(path.substr(5).size() - 1) + "\r\n\r\n" + path.substr(6);
            }
        }
    }
    else if (method == "GET" && path.substr(1,11) == "user-agent")
    {
        size_t pos = request.find("User-Agent");

        std::string user_agent_body = request.substr(pos + 12);
        std::cout << user_agent_body;

        message = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " + std::to_string(user_agent_body.size() - 4) + "\r\n\r\n" + user_agent_body; // -4 because of \r\n 
    }
    else if (method == "GET" && path.substr(1, 5) == "files")
    {
        if (path.size() <= 7)
        {
            message = "HTTP/1.1 400 Bad Request\r\n\r\n";
        }
        else 
        {
            std::string filename = base_directory + "/" + path.substr(7);

            if (is_file_exists(filename))
            {
                std::ifstream ifs(filename);
                std::string file_content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());

                message = "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + std::to_string(file_content.size()) + "\r\n\r\n" + file_content; 
            }
            else 
            {
                std::cerr << "File does not exist\n";
                message = "HTTP/1.1 404 Not Found\r\n\r\n";
            }
        }
    }
    else if (method == "POST" && path.substr(1, 5) == "files")
    {
        if (path.size() <= 7)
        {
            message = "HTTP/1.1 400 Bad Request\r\n\r\n";
        }
        else 
        {
            std::string post_path = base_directory + "/" + path.substr(7);

            size_t body_pos = request.find("\r\n\r\n");
            if (body_pos == std::string::npos) 
            {
                std::cout << "No body in request\n"; 
                return;
            }
            std::string body = request.substr(body_pos + 4);
            size_t last_newline = body.find_last_of("\r\n");
            std::string last_line;

            if (last_newline == std::string::npos) 
                last_line = body;
            else 
                last_line = body.substr(last_newline + 1);

            std::ofstream post_file(post_path);
            post_file << last_line;
            post_file.close();

            message = "HTTP/1.1 201 Created\r\n\r\n";
        }
    }
    else 
        message = "HTTP/1.1 404 Not Found\r\n\r\n";

    send(client_accept, message.c_str(), message.size(), 0);
    close(client_accept);
}

int main(int argc, char **argv) 
{
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;

    std::cout << "Logs from your program will appear here!\n";

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) 
    {
        std::cerr << "Failed to create server socket\n";
        return 1;
    }

    int reuse = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) 
    {
        std::cerr << "setsockopt failed\n";
        return 1;
    }

    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(4221);

    if (bind(server_fd, (struct sockaddr *) &server_addr, sizeof(server_addr)) != 0) 
    {
        std::cerr << "Failed to bind to port 4221\n";
        return 1;
    }

    int connection_backlog = 5;
    if (listen(server_fd, connection_backlog) != 0) 
    {
        std::cerr << "listen failed\n";
        return 1;
    }

    if (argc >= 3 && std::string(argv[1]) == "--directory")
    {
        base_directory = std::string(argv[2]);
    }

    while (true)
    {
        struct sockaddr_in client_addr;
        int client_addr_len = sizeof(client_addr);

        int client_accept = accept(server_fd, (struct sockaddr *) &client_addr, (socklen_t *) &client_addr_len);
        if (client_accept < 0) 
        {
            std::cerr << "accept failed\n";
            continue;
        }

        std::thread(handle_client, client_accept).detach();
    }

    close(server_fd);

    return 0;
}
