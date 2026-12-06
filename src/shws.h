#ifndef SHWS_H
#define SHWS_H

/* single header web server
 * it is very simple & primitive
 * returns the socket to the user
 * also blocking (for multithreaded wrap the setup in a thread)
 */

#ifdef SHWS_IMPLEMENTATION

#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* yes.. debug stuff */
#ifdef DEBUG
#include <stdarg.h>

static size_t __shws_debug_allocations = 0;
static size_t __shws_debug_frees = 0;

static inline void *__shws_malloc(size_t sz) {
  __shws_debug_allocations++;
  return malloc(sz);
}

static inline void __shws_free(void *ptr) {
  if (ptr != NULL) {
    __shws_debug_frees++;
    free(ptr);
  }
}

static inline void __shws_debug_out(const char *file, int line,
                                    const char *message, ...) {
  fprintf(stdout, "\033[33m**DEBUG** ");

  va_list args;
  va_start(args, message);
  vfprintf(stdout, message, args);
  va_end(args);

  fprintf(stdout, " [in:%s(%d)]\033[0m\n", file, line);
  fflush(stdout);
}

#define malloc __shws_malloc
#define free __shws_free_debug
#define __DEBUG_OUT(expression, ...)                                           \
  __shws_debug_out(__FILE__, __LINE__, expression, ##__VA_ARGS__)
#else

#define __DEBUG_OUT(...) ((void)0)

#endif
/* end of debug stuff */

#define MAX_HEADER_SIZE 8192                /* 8kb limit */
#define MAX_PAYLOAD_SIZE (10 * 1024 * 1024) /* 10mb limit */
#define CHUNKS_BUFFER_SIZE 1024

/* -- external -- */
struct shws_header {
  char *key;
  char *value;
};

struct shws_headers_vec {
  struct shws_header *headers;
  size_t size;
};

struct shws_raw_body {
  char *body;
  size_t size;
};

struct shws_request {
  int client_fd;
  char *path;         /* for example: /index.html */
  char *query;        /* for example: id=10&ref=pg */
  char *method;       /* like GET, POST, PATCH, etc.. */
  char *http_version; /* for exxample: HTTP/1.1 */
  struct shws_raw_body raw_body;
  struct shws_headers_vec headers;
};

typedef void (*shws_handler)(struct shws_request req);

struct shws_config {
  int port;
  char *hostname;
  shws_handler handler;
  int backlog;
  int close_after_calling_handler;
};

/* -- internal -- */
int __shws_read_exact(int client_fd, size_t amount, char *allocated_buf) {
  size_t bytes_received = 0;
  while (bytes_received < amount) {
    ssize_t res = recv(client_fd, allocated_buf + bytes_received,
                       amount - bytes_received, 0);
    if (res <= 0) {
      return -1;
    }

    bytes_received += res;
  }

  return 0;
}

void __shws_write_http_response(int client_fd, int status_code,
                                const char *status_message) {
  char body[128];
  char response[512];

  int body_len =
      snprintf(body, sizeof(body), "%d %s\n", status_code, status_message);

  int response_len = snprintf(response, sizeof(response),
                              "HTTP/1.1 %d %s\r\n"
                              "Content-Type: text/plain\r\n"
                              "Content-Length: %d\r\n"
                              "Connection: close\r\n"
                              "\r\n"
                              "%s",
                              status_code, status_message, body_len, body);

  __DEBUG_OUT("sent http response from internals to client fd %d", client_fd);

  if (response_len > 0) {
    send(client_fd, response, response_len, 0);
  }
}

struct shws_header __shws_get_header(const char *key, struct shws_request *req,
                                     int *found) {

  struct shws_header found_header;

  *found = 0;
  for (int i = 0; i < req->headers.size; i++) {
    if (strcmp(req->headers.headers[i].key, key) == 0) {
      *found = 1;
      found_header = req->headers.headers[i];
      break;
    }
  }

  return found_header;
}

int __shws_decode_headers(char *buffer, size_t size,
                          struct shws_request *out_req) {
  char *token = strtok(buffer, "\r\n");
  if (!token)
    return -1;

  /* remember.. our first line can be easily decoded since its just METHOD PATH
   * VERSION */

  char *raw_method = (char *)malloc(sizeof(char) * 16);
  char *raw_path = (char *)malloc(sizeof(char) * 2048);
  char *raw_version = (char *)malloc(sizeof(char) * 16);

  if (sscanf(token, "%15s %2047s %15s", raw_method, raw_path, raw_version) <
      3) {
    /* malformed */
    free(raw_method);
    free(raw_path);
    free(raw_version);
    return -1;
  }

  out_req->http_version = raw_version;
  out_req->method = raw_method;

  char *question_mark = strchr(raw_path, '?');
  if (question_mark != NULL) {
    *question_mark = '\0';
    out_req->path = raw_path;
    out_req->query = question_mark + 1;
  } else {
    out_req->path = raw_path;
    out_req->query = NULL;
  }

  /* then the main part.. key and headers! */
  token = strtok(NULL, "\r\n");

  while (token != NULL) {
    char *key_and_val = token;

    token = strtok(NULL, "\r\n");

    char *colon = strchr(key_and_val, ':');
    if (colon == NULL) {
      continue; /* couldnt find colon */
    }

    *colon = '\0'; /* honestly i need a string builder.. all these null
                      terminations are hurting my brain */
    char *raw_key = key_and_val;
    char *raw_val = colon + 1;

    char *key = (char *)malloc(sizeof(char) * 256);
    char *value = (char *)malloc(sizeof(char) * 4096);

    if (key == NULL || value == NULL) {
      free(key);
      free(value);
      return -1;
    }

    snprintf(key, 256, "%s", raw_key);

    /* ugly way to trim leading spaces from value */
    while (*raw_val == ' ' || *raw_val == '\t') {
      raw_val++;
    }

    snprintf(value, 4096, "%s", raw_val);

    for (char *c = key; *c != '\0'; c++) {
      *c = (char)tolower(*c);
    }

    struct shws_header *new_headers = (struct shws_header *)realloc(
        out_req->headers.headers,
        sizeof(struct shws_header) * (out_req->headers.size + 1));

    if (new_headers == NULL) {
      free(key);
      free(value);
      return -1;
    }

    out_req->headers.headers = new_headers;
    out_req->headers.headers[out_req->headers.size].key = key;
    out_req->headers.headers[out_req->headers.size].value = value;
    out_req->headers.size++;
  }

  return 0;
}

/* handle content length stuff */
int __shws_read_body_using_content_length(int client_fd,
                                          struct shws_header content_length,
                                          struct shws_request *out_req) {
  __DEBUG_OUT("reading body using content length...");
  /* handle content-length */
  char *cl_as_str = content_length.value;
  /* just to make sure it is an actual number... */
  int is_a_num = 1;
  for (char *c = cl_as_str; *c != '\0'; c++) {
    if (!isnumber(*c)) {
      is_a_num = 0;
      break;
    }
  }

  if (is_a_num == 0) {
    __shws_write_http_response(client_fd, 400, "Bad Request");
    return -1;
  }

  size_t cl = atoi(cl_as_str);

  /* in the unlikely scenario cl is bigger than our payload */
  if (cl > MAX_PAYLOAD_SIZE) {
    __shws_write_http_response(client_fd, 413, "Content Too Large");
    return -1;
  }

  /* we read the exact bytes provided to us by content-length */
  char *raw_body = (char *)malloc(sizeof(char) * (cl + 1));

  if (raw_body == NULL) {
    __shws_write_http_response(client_fd, 500, "Internal Server Error");
    return -1;
  }

  int status = __shws_read_exact(client_fd, cl, raw_body);
  if (status < 0) {
    __shws_write_http_response(client_fd, 500, "Internal Server Error");
    return -1;
  }

  out_req->raw_body.size = cl;
  raw_body[cl] = '\0';
  out_req->raw_body.body = raw_body;

  return 0;
}

int __shws_read_body_using_chunked_encoding(int client_fd,
                                            struct shws_request *out_req) {
  /* not yet implemented -> maybe soon */
  __shws_write_http_response(out_req->client_fd, 501, "Not Implemented");
  return -1;
}

int __shws_handle_client(int client_fd, struct shws_request *out_req) {
  /* here we parse the request
   * its important to note we take care of Transfer-Encoding: chunked
   * or when content-length is provided.
   * we essentially read until \r\n\r\n as well
   * we also must verify certain headers as to be present
   * seems simple -> except we are in C so it isn't as simple as we want it to
   * be.
   */

  /* read headers */
  char *buf = (char *)malloc(MAX_HEADER_SIZE);
  if (!buf)
    return -1;

  size_t bytes_read = 0;
  int state = 0;

  while (bytes_read < MAX_HEADER_SIZE - 1) {
    char c;
    /* we read 1 byte at a time */
    ssize_t res = recv(client_fd, &c, 1, 0);
    if (res <= 0) {
      __DEBUG_OUT("error on recv");
      free(buf);
      return -1; /* conn closed OR socket err */
    }

    buf[bytes_read] = c;
    bytes_read++;

    if (state == 0 && c == '\r')
      state = 1;
    else if (state == 1 && c == '\n')
      state = 2;
    else if (state == 2 && c == '\r')
      state = 3;
    else if (state == 3 && c == '\n') {
      state = 4; /*means we reached the full body limit */
      break;
    } else {
      /* reset */
      if (c == '\r') {
        state = 1;
      } else {
        state = 0;
      }
    }
  }

  if (state != 4) {
    /* exceeded max_header_size without finding \r\n\r\n */
    free(buf);
    return -1;
  }

  buf[bytes_read] = '\0'; /* null terminate obviously.. */

  /* now we can parse headers */
  if (__shws_decode_headers(buf, bytes_read, out_req) == -1) {
    return -1;
  }

  /* and we check content length + transfer encoding */
  int found_cl = 0;
  int found_te = 0;
  struct shws_header content_length =
      __shws_get_header("content-length", out_req, &found_cl);
  struct shws_header transfer_encoding =
      __shws_get_header("transfer-encoding", out_req, &found_te);

  if (found_cl == 1 && found_te == 1) {
    /* reject both */
    __shws_write_http_response(client_fd, 400, "Bad Request");
    return -1;
  }

  if (found_te == 1) {
    /* handle transfer-encoding */
    if (strcmp(transfer_encoding.value, "chunked") != 0) {
      __shws_write_http_response(client_fd, 400, "Bad Request");
      return -1;
    }

    return __shws_read_body_using_chunked_encoding(client_fd, out_req);
  } else if (found_cl == 1) {
    return __shws_read_body_using_content_length(client_fd, content_length,
                                                 out_req);
  }

  /* otherwise.. we don't need to handle anything (no body) */
  /* and all done! :] */
  return 0;
}

void __shws_cleanup_request(struct shws_request req) {
  /* ensure we free the raw body char which we allocated earlier */
  if (req.method != NULL) {
    free(req.method);
  }

  if (req.method != NULL) {
    free(req.path);
  }

  if (req.method != NULL) {
    free(req.http_version);
  }

  for (size_t i = 0; i < req.headers.size; i++) {
    if (req.headers.headers[i].key != NULL) {
      free(req.headers.headers[i].key);
    }

    if (req.headers.headers[i].value != NULL) {
      free(req.headers.headers[i].value);
    }
  }

  if (req.headers.headers != NULL) {
    free(req.headers.headers);
  }

  if (req.raw_body.body != NULL || req.raw_body.size == 0)
    free(req.raw_body.body);
}

/* -- external -- */

struct shws_config *shws_new_config(int port, const char *hostname,
                                    shws_handler handler, int backlog,
                                    int close_after_calling_handler) {
  struct shws_config *cfg =
      (struct shws_config *)malloc(sizeof(struct shws_config));
  if (cfg == NULL) {
    fprintf(stderr, "unable to create config | malloc error");
    abort();
  }

  cfg->port = port;

  /* malloc for the hostname */
  char *hostname_mem = (char *)malloc(sizeof(char) * strlen(hostname));
  if (hostname_mem == NULL) {
    fprintf(stderr, "unable to create config | malloc error");
    exit(EXIT_FAILURE);
  }
  strcpy(hostname_mem, hostname);
  cfg->hostname = hostname_mem;

  cfg->handler = handler;
  cfg->backlog = backlog;
  cfg->close_after_calling_handler = close_after_calling_handler;

  return cfg;
}

void shws_free_config(struct shws_config *cfg) {
  free(cfg->hostname);
  free(cfg);
}

/* blocking web server */
void shws_setup_and_run(struct shws_config *cfg) {
  int server_fd, client_fd;
  struct sockaddr_in address;

  /* create TCP socket (ipv4) */
  server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd == -1) {
    fprintf(stderr, "socket failed\n");
    exit(EXIT_FAILURE);
  }

  int opt = 1;
  /* also enable address and port reuse by default */
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
    fprintf(stderr, "setsockopt SO_REUSEADDR failed\n");
    close(server_fd);
    exit(EXIT_FAILURE);
  }

  /* init addres structure and bind */
  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(cfg->port);

  if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
    fprintf(stderr, "bind failed\n");
    close(server_fd);
    exit(EXIT_FAILURE);
  }

  if (listen(server_fd, cfg->backlog) == -1) {
    fprintf(stderr, "listen failed");
    close(server_fd);
    exit(EXIT_FAILURE);
  }

  /* then our actual server loop */
  while (1) {
    client_fd = accept(server_fd, NULL, NULL);
    if (client_fd == -1) {
      fprintf(stderr, "accept failed\n");
      continue;
    }

    __DEBUG_OUT("accepted new client w/ fd: %d", client_fd);

    /* new request */
    struct shws_request req;

    req.raw_body.body = NULL;
    req.raw_body.size = 0;

    req.headers.size = 0;
    /* yep.. dont forget to initialise to NULL (learnt the hard way) */
    req.headers.headers = NULL;

    req.http_version = NULL;
    req.method = NULL;
    req.query = NULL;
    req.path = NULL;

    req.client_fd = client_fd;

    /* pass to the handle client (this does a malloc on the body) */
    int status = __shws_handle_client(client_fd, &req);

    if (status == -1) {
      __DEBUG_OUT("closed client w/ fd %d due to error", client_fd);
      close(client_fd);
      __shws_cleanup_request(req); /* prevent memory leak */
      continue;
    }

    if (cfg->handler != NULL) {
      cfg->handler(req);
    }

    if (cfg->close_after_calling_handler == 1) {
      __DEBUG_OUT("closed client w/ fd according to provided configuration: %d",
                  client_fd);
      close(client_fd);
    }

    __shws_cleanup_request(req);

    __DEBUG_OUT("allocs: %d | frees: %d | (should exist 2 objects not freed "
                "right now)",
                __shws_debug_allocations, __shws_debug_frees);
  }

  close(server_fd);
  return;
}
void shws_free_request_copy(struct shws_request *request_copy) {
  if (!request_copy)
    return;

  free(request_copy->path);
  free(request_copy->query); /* query was an independent strdup allocation in
                                request copy so we free this time */
  free(request_copy->method);
  free(request_copy->http_version);
  free(request_copy->raw_body.body);

  if (request_copy->headers.headers) {
    for (int i = 0; i < request_copy->headers.size; i++) {
      free(request_copy->headers.headers[i].key);
      free(request_copy->headers.headers[i].value);
    }
    free(request_copy->headers.headers);
  }

  free(request_copy);
}

struct shws_request *
shws_make_request_copy(struct shws_request original_request) {
  struct shws_request *copy =
      (struct shws_request *)malloc(sizeof(struct shws_request));
  if (!copy) {
    return NULL;
  }

  memset(copy, 0, sizeof(struct shws_request));
  copy->client_fd = original_request.client_fd;

  /* duplicate request line strings */
  if (original_request.method) {
    copy->method = strdup(original_request.method);
    if (!copy->method)
      goto cleanup;
  }

  if (original_request.path) {
    copy->path = strdup(original_request.path);
    if (!copy->path)
      goto cleanup;
  }

  if (original_request.query) {
    copy->query = strdup(original_request.query);
    if (!copy->query)
      goto cleanup;
  }

  if (original_request.http_version) {
    copy->http_version = strdup(original_request.http_version);
    if (!copy->http_version)
      goto cleanup;
  }

  /* copy the raw body */
  copy->raw_body.size = original_request.raw_body.size;
  if (original_request.raw_body.body && original_request.raw_body.size > 0) {
    copy->raw_body.body =
        (char *)malloc(sizeof(char) * (original_request.raw_body.size + 1));
    if (!copy->raw_body.body)
      goto cleanup;

    memcpy(copy->raw_body.body, original_request.raw_body.body,
           original_request.raw_body.size);
    copy->raw_body.body[original_request.raw_body.size] =
        '\0'; /* i hate c strings */
  }

  /* then deep copy the headers */
  copy->headers.size = original_request.headers.size;
  if (original_request.headers.size > 0 && original_request.headers.headers) {
    copy->headers.headers = (struct shws_header *)malloc(
        sizeof(struct shws_header) * original_request.headers.size);
    if (!copy->headers.headers)
      goto cleanup;

    memset(copy->headers.headers, 0,
           sizeof(struct shws_header) * original_request.headers.size);

    for (int i = 0; i < original_request.headers.size; i++) {
      if (original_request.headers.headers[i].key) {
        copy->headers.headers[i].key =
            strdup(original_request.headers.headers[i].key);
        if (!copy->headers.headers[i].key)
          goto cleanup;
      }
      if (original_request.headers.headers[i].value) {
        copy->headers.headers[i].value =
            strdup(original_request.headers.headers[i].value);
        if (!copy->headers.headers[i].value)
          goto cleanup;
      }
    }
  }

  return copy;

cleanup:
  shws_free_request_copy(copy);
  return NULL;
}

#endif
#endif
