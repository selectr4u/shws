# shws (Single Header Web Server)

shws is a single header web server, and _simple_. You create a configuration, where you pass configuration values and a handler, and then call the `shws_setup_and_run(cfg)` function, and all done.

It is also a `HTTP/1.1` server (but I can't give a guarantee it adheres to all the specification).

_note: this is single-threaded, no windows support_

# usage

Simply drop the header file in your project and include it like this:

```c
#define SHWS_IMPLEMENTATION
#include "shws.h"
```

You can then setup a web server like this:

```c
  struct shws_config *cfg =
      shws_new_config(8059, "127.0.0.1", req_handler, 5, 1);
  shws_setup_and_run(cfg);
```

The function definition for `shws_new_config` is:

```c
shws_new_config(int port, const char* hostname, shws_handler handler, int backlog, int close_after_calling_handler)
```

The `backlog` is how many requests the socket will 'queue' up for you, and the `close_after_calling_handler` will close the client immediately after the handler has been called if you pass it a 1 (pass it a zero to disable it).

The request handler definition is:

```c
typedef void (*shws_handler)(struct shws_request req);
```

The request is provided to the handler, and looks like:

```c
  int client_fd;
  char *path;
  char *query;
  char *method;
  char *http_version;
  struct shws_raw_body raw_body;
  struct shws_headers_vec headers;
```

The `raw_body` is a structure which holds an allocated body string and the size of it, and `headers` holds an allocated array of `shws_header`s. The `shws_header` itself has an allocated `key` and `value` in it.

**important:** the server cleans up this request fully after the handler has been called so if you want this to persist, you must copy all the values (there is a helper function for this)

# why

Found that some of my projects for CLI tools that I make for myself (to make life easier) sometimes need a drop in web server or something to serve a page. I also used it as a 'learning tool' (just to get into networking a bit more).

# what it cannot yet do / things that could be added

There is no support (inside) for compression decoding. At the moment that is _technically_ able to be done by the handler.

There is also no support for chunked transfer encoding.

It is also not multithreaded (although you could implement worker pools that take off from the main gateway)

I will also look at adding tests to it (I just need to think how you reliably test a web server...)
