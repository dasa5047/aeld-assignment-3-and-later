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

static volatile sig_atomic_t caught_signal = 0;

static void signal_handler(int signo)
{
    (void)signo;
    caught_signal = 1;
}

int append_to_file(const char *data, size_t len)
{
    // Open file for appending, create if missing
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
    close(fd);
    return 0;
}

int send_file_to_client(int clientfd)
{
    int fd = open(DATA_FILE, O_RDONLY);
    if (fd == -1) {
        syslog(LOG_ERR, "open %s for read: %s", DATA_FILE, strerror(errno));
        return -1;
    }
    // Read the file in chunks and send each one completely
    char filebuf[1024];
    ssize_t n;
    while ((n = read(fd, filebuf, sizeof filebuf)) > 0) {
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
    if (n == -1) {
        syslog(LOG_ERR, "read %s: %s", DATA_FILE, strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int handle_client(int clientfd)
{
    char chunk[1024];
    char *buf = NULL;
    size_t buf_len = 0;

    while (!caught_signal) {
        ssize_t received = recv(clientfd, chunk, sizeof chunk, 0);
        if (received == 0) {
            // client closed the connection
            break;
        }
        if (received == -1) {
            if (errno != EINTR) {
                syslog(LOG_ERR, "recv: %s", strerror(errno));
            }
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

        // a newline completes the packet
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
    // check mode: daemon or foreground
    int daemon_mode = (argc == 2 && strcmp(argv[1], "-d") == 0);

    openlog("aesdsocket", LOG_PID | LOG_PERROR, LOG_USER);
    syslog(LOG_INFO, "aesdsocket starting");

    // Set up signal handling for SIGINT and SIGTERM
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = signal_handler;
    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1) {
        syslog(LOG_ERR, "sigaction: %s", strerror(errno));
        closelog();
        return -1;
    }

    // Set up the hints structure for getaddrinfo
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    int info_status = getaddrinfo(NULL, "9000", &hints, &res);
    if (info_status != 0) {
        syslog(LOG_ERR, "getaddrinfo: %s", gai_strerror(info_status));
        closelog();
        return -1;
    }

    int sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sockfd == -1) {
        syslog(LOG_ERR, "socket: %s", strerror(errno));
        freeaddrinfo(res);
        closelog();
        return -1;
    }

    int socket_opt = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_REUSEADDR, &socket_opt, sizeof socket_opt) == -1) {
        syslog(LOG_ERR, "setsockopt: %s", strerror(errno));
        close(sockfd);
        freeaddrinfo(res);
        closelog();
        return -1;
    }

    int bind_status = bind(sockfd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    if (bind_status == -1) {
        syslog(LOG_ERR, "bind: %s", strerror(errno));
        close(sockfd);
        closelog();
        return -1;
    }

    if (listen(sockfd, 10) == -1) {
        syslog(LOG_ERR, "listen: %s", strerror(errno));
        close(sockfd);
        closelog();
        return -1;
    }

        // Become a daemon only after bind/listen succeeded
    if (daemon_mode) {
        pid_t pid = fork();
        if (pid == -1) {
            syslog(LOG_ERR, "fork: %s", strerror(errno));
            close(sockfd);
            closelog();
            return -1;
        }
        if (pid > 0) {
            // parent: daemon started, exit and return the shell prompt
            exit(0);
        }
        // child: detach from the terminal
        if (setsid() == -1) {
            syslog(LOG_ERR, "setsid: %s", strerror(errno));
            close(sockfd);
            closelog();
            return -1;
        }
        if (chdir("/") == -1) {
            syslog(LOG_ERR, "chdir: %s", strerror(errno));
        }
        int devnull = open("/dev/null", O_RDWR);
        if (devnull != -1) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
    }
    syslog(LOG_INFO, "listening on port 9000");

    struct sockaddr_storage client_addr;
    socklen_t client_addr_len;
    char client_ip[INET_ADDRSTRLEN];
    int clientfd;

    // main loop for client connections
    while (!caught_signal) {
        client_addr_len = sizeof client_addr;
        clientfd = accept(sockfd, (struct sockaddr *)&client_addr, &client_addr_len);
        if (clientfd == -1) {
            if (errno != EINTR) {
                syslog(LOG_ERR, "accept: %s", strerror(errno));
            }
            continue;   // loop condition re-checks caught_signal
        }
        inet_ntop(client_addr.ss_family, &((struct sockaddr_in *)&client_addr)->sin_addr,
                  client_ip, sizeof client_ip);
        syslog(LOG_INFO, "Accepted connection from %s", client_ip);

        if (handle_client(clientfd) == -1) {
            syslog(LOG_ERR, "Error handling client %s", client_ip);
        }

        close(clientfd);
        syslog(LOG_INFO, "Closed connection from %s", client_ip);
    }

    // cleanup on exit
    if (caught_signal) {
        syslog(LOG_INFO, "Caught signal, exiting");
    }
    close(sockfd);
    remove(DATA_FILE);
    closelog();
    return 0;
}