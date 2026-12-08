#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <syslog.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>
#include <arpa/inet.h>

#define DATA_FILE "/var/tmp/aesdsocketdata"


int append_to_file(const char *data, size_t len)
{
    // Open File
    int fd = open(DATA_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd == -1) {
        syslog(LOG_ERR, "open %s: %s", DATA_FILE, strerror(errno));
        return -1;
    }
    // Write data to file
    ssize_t written = write(fd, data, len);
    if (written == -1 || (size_t)written != len) {
        syslog(LOG_ERR, "write %s: %s", DATA_FILE, strerror(errno));
        close(fd);
        return -1;
    }
    // Close file
    close(fd);
    return 0;
}

int send_file_to_client(int clientfd)
{
    // Open File
    int fd = open(DATA_FILE, O_RDONLY);
    if (fd == -1) {
        syslog(LOG_ERR, "open %s for read: %s", DATA_FILE, strerror(errno));
        return -1;
    }
    // Read File
    char filebuf[1024];
    ssize_t n;
    while ((n = read(fd, filebuf, sizeof filebuf)) > 0) {
        // Send data to client
        ssize_t sent_total = 0;
        while (sent_total < n) {
            ssize_t sent = send(clientfd, filebuf + sent_total, n - sent_total, 0);
            if (sent == -1) {
                syslog(LOG_ERR, "send: %s", strerror(errno));
                close(fd);
                return -1;
            }
            sent_total += sent;
        }
    }
    // Check for read error
    if (n == -1) {
        syslog(LOG_ERR, "read %s: %s", DATA_FILE, strerror(errno));
        close(fd);
        return -1;
    }
    // Close file
    close(fd);
    return 0;
}

int handle_client(int clientfd)
{
    char chunk[1024];
    char *buf = NULL;
    size_t buf_len = 0;

    while (1) {
        ssize_t received = recv(clientfd, chunk, sizeof chunk, 0);
        if (received == 0) {
            // no clients
            break;
        }
        if (received == -1) {
            syslog(LOG_ERR, "recv: %s", strerror(errno));
            break;
        }

        // expand buffer for new data
        char *new_buf = realloc(buf, buf_len + received);
        if (!new_buf) {
            syslog(LOG_ERR, "realloc: %s", strerror(errno));
            free(buf);
            return -1;
        }
        buf = new_buf;
        memcpy(buf + buf_len, chunk, received);
        buf_len += received;

        if (memchr(buf, '\n', buf_len)) {
            if (append_to_file(buf, buf_len) == -1) {
                syslog(LOG_ERR, "failed to append packet");
            }
            if (send_file_to_client(clientfd) == -1) {
                syslog(LOG_ERR, "failed to send file to client");
            }
            free(buf); buf = NULL; buf_len = 0;
        }
    }
    free(buf);

    return 0;
}





int main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    openlog("aesdsocket", LOG_PID | LOG_PERROR, LOG_USER);
    syslog(LOG_INFO, "aesdsocket starting");

    // Set up the hints structure for getaddrinfo
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    // get address info
    int info_status = getaddrinfo(NULL, "9000", &hints, &res);

    //check for errors
    if (info_status != 0) {
        syslog(LOG_ERR, "getaddrinfo: %s", gai_strerror(info_status));
        closelog();
        return -1;
    }
    // create socket

    int sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sockfd == -1) {
        syslog(LOG_ERR, "socket: %s", strerror(errno));
        freeaddrinfo(res);
        closelog();
        return -1;
    }
    // set socket options
    int socket_opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &socket_opt, sizeof socket_opt) == -1) {
        syslog(LOG_ERR, "setsockopt: %s", strerror(errno));
        close(sockfd);
        freeaddrinfo(res);
        closelog();
        return -1;
    }

    // bind it 
    int bind_status = bind(sockfd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);           
    if (bind_status == -1) {
        syslog(LOG_ERR, "bind: %s", strerror(errno));
        close(sockfd);
        closelog();
        return -1;
    }

    // listen
    if (listen(sockfd, 10) == -1) {
        syslog(LOG_ERR, "listen: %s", strerror(errno));
        close(sockfd);
        closelog();
        return -1;
    }

    // notify server up and running
    syslog(LOG_INFO, "listening on port 9000");

    // variable declarations for client connection
    struct sockaddr_storage client_addr;
    socklen_t client_addr_len = sizeof client_addr;
    char client_ip[INET_ADDRSTRLEN];
    int clientfd;


    // main loop for cleint connections
    while (1) {
        client_addr_len = sizeof client_addr;
        clientfd = accept(sockfd, (struct sockaddr *)&client_addr, &client_addr_len);
        if (clientfd == -1) {
            syslog(LOG_ERR, "accept: %s", strerror(errno));
            continue;
        }
        inet_ntop(client_addr.ss_family, &((struct sockaddr_in *)&client_addr)->sin_addr, client_ip, sizeof client_ip);
        syslog(LOG_INFO, "Accepted connection from %s", client_ip);



        // handle client connection
        int client_status = handle_client(clientfd);
        if (client_status == -1) {
            syslog(LOG_ERR, "Error handling client %s", client_ip);
        }


        close(clientfd);
        syslog(LOG_INFO, "Closed connection from %s", client_ip);
    }


    close(sockfd);
    closelog();
    return 0;
}



