#ifndef BLINK_RUNTIME_H
#define BLINK_RUNTIME_H

/* Core runtime: alloc, list, map, bytes, strings, file I/O, closures, effects */
#include "runtime_core.h"
#include "runtime_errno.h"

/* Feature modules */
#include "runtime_tcp.h"
#include "runtime_unix_socket.h"
#include "runtime_thread.h"
#include "runtime_process.h"
#include "runtime_signal.h"
#include "runtime_test.h"
#include "runtime_db.h"
#include "runtime_stdio.h"
#include "runtime_term.h"
#include "runtime_tls.h"
#include "runtime_argon2.h"
#include "runtime_trace.h"
#include "runtime_trace_log.h"
#include "runtime_request.h"
#include "runtime_http_server.h"

#endif /* BLINK_RUNTIME_H */
