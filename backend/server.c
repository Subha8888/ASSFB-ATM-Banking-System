/*
 * ASSFB academic banking demo backend.
 * Uses SQLite3 persistence and serves both the JSON API and static frontend.
 * Academic demo only — not suitable for real banking or production use.
 */
#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "Ws2_32.lib")
#endif
typedef SOCKET socket_t;
#define CLOSESOCK closesocket
#define STRCASECMP _stricmp
#define STRNCASECMP _strnicmp
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <strings.h>
typedef int socket_t;
#define CLOSESOCK close
#define STRCASECMP strcasecmp
#define STRNCASECMP strncasecmp
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <time.h>
#include "sqlite3.h"

static int PORT=8080;
#define MAX_REQ 131072
static sqlite3 *db = NULL;
static char g_base_dir[1024] = ".";

/* ---------- Dynamic String Buffer & JSON Escaping ---------- */
typedef struct {
  char *data;
  size_t len;
  size_t cap;
} StrBuf;

static int sb_init(StrBuf *sb, size_t cap) {
  sb->cap = cap < 256 ? 256 : cap;
  sb->data = (char *)malloc(sb->cap);
  sb->len = 0;
  if (!sb->data) return 0;
  sb->data[0] = '\0';
  return 1;
}

static void sb_free(StrBuf *sb) {
  free(sb->data);
  sb->data = NULL;
  sb->len = 0;
  sb->cap = 0;
}

static int sb_ensure(StrBuf *sb, size_t extra) {
  if (sb->len + extra + 1 <= sb->cap) return 1;
  size_t ncap = sb->cap * 2;
  while (ncap < sb->len + extra + 1) ncap *= 2;
  char *nd = (char *)realloc(sb->data, ncap);
  if (!nd) return 0;
  sb->data = nd;
  sb->cap = ncap;
  return 1;
}

static void sb_append_n(StrBuf *sb, const char *s, size_t n) {
  if (!s || !n) return;
  if (!sb_ensure(sb, n)) return;
  memcpy(sb->data + sb->len, s, n);
  sb->len += n;
  sb->data[sb->len] = '\0';
}

static void sb_append(StrBuf *sb, const char *s) {
  if (s) sb_append_n(sb, s, strlen(s));
}

static void sb_appendf(StrBuf *sb, const char *fmt, ...) {
  va_list ap, ap2;
  va_start(ap, fmt);
  va_copy(ap2, ap);
  int need = vsnprintf(NULL, 0, fmt, ap);
  va_end(ap);
  if (need > 0 && sb_ensure(sb, (size_t)need)) {
    vsnprintf(sb->data + sb->len, sb->cap - sb->len, fmt, ap2);
    sb->len += (size_t)need;
  }
  va_end(ap2);
}

static void sb_append_json_str(StrBuf *sb, const char *s) {
  sb_append_n(sb, "\"", 1);
  if (s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
      unsigned char c = *p;
      if (c == '"') sb_append(sb, "\\\"");
      else if (c == '\\') sb_append(sb, "\\\\");
      else if (c == '\b') sb_append(sb, "\\b");
      else if (c == '\f') sb_append(sb, "\\f");
      else if (c == '\n') sb_append(sb, "\\n");
      else if (c == '\r') sb_append(sb, "\\r");
      else if (c == '\t') sb_append(sb, "\\t");
      else if (c < 0x20) sb_appendf(sb, "\\u%04x", c);
      else sb_append_n(sb, (const char *)&c, 1);
    }
  }
  sb_append_n(sb, "\"", 1);
}

/* ---------- Utility Helpers ---------- */
static void init_base_dir(const char *argv0) {
  char path[1024] = "";
#ifdef _WIN32
  DWORD n = GetModuleFileNameA(NULL, path, sizeof(path) - 1);
  if (n > 0 && n < sizeof(path)) path[n] = '\0';
#else
  ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
  if (n > 0) path[n] = '\0';
  else if (argv0) snprintf(path, sizeof(path), "%s", argv0);
#endif
  if (!path[0] && argv0) snprintf(path, sizeof(path), "%s", argv0);
  char *slash1 = strrchr(path, '/');
  char *slash2 = strrchr(path, '\\');
  char *sep = slash1 > slash2 ? slash1 : slash2;
  if (sep) {
    *sep = '\0';
    snprintf(g_base_dir, sizeof(g_base_dir), "%s", path);
  } else {
    snprintf(g_base_dir, sizeof(g_base_dir), ".");
  }
}

static void now_local(char *buf, size_t n) {
  time_t t = time(NULL);
  struct tm *tmv = localtime(&t);
  if (tmv) strftime(buf, n, "%Y-%m-%d %H:%M:%S", tmv);
  else snprintf(buf, n, "2026-01-01 00:00:00");
}

static void trim_inplace(char *s) {
  if (!s) return;
  size_t len = strlen(s);
  size_t start = 0;
  while (start < len && isspace((unsigned char)s[start])) start++;
  size_t end = len;
  while (end > start && isspace((unsigned char)s[end - 1])) end--;
  if (start > 0) memmove(s, s + start, end - start);
  s[end - start] = '\0';
}

static int is_valid_pin(const char *p) {
  if (!p || strlen(p) != 4) return 0;
  for (int i = 0; i < 4; i++) {
    if (!isdigit((unsigned char)p[i])) return 0;
  }
  return 1;
}

static int is_valid_id(const char *s, size_t min_len, size_t max_len) {
  if (!s) return 0;
  size_t len = strlen(s);
  if (len < min_len || len > max_len) return 0;
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)s[i];
    if (isspace(c) || c < 0x20 || c == '"' || c == '\\') return 0;
  }
  return 1;
}

static int is_valid_account_type(const char *t) {
  return !strcmp(t, "Savings") || !strcmp(t, "Current") || !strcmp(t, "Student");
}

static const char *col_str(sqlite3_stmt *st, int idx, const char *fallback) {
  const unsigned char *v = sqlite3_column_text(st, idx);
  return v ? (const char *)v : fallback;
}

/* ---------- HTTP Helpers ---------- */
static void send_response_n(socket_t s, const char *status, const char *type,
                            const char *extra_hdrs, const char *body, size_t body_len) {
  char h[1024];
  snprintf(h, sizeof(h),
           "HTTP/1.1 %s\r\n"
           "Content-Type: %s\r\n"
           "Access-Control-Allow-Origin: *\r\n"
           "Access-Control-Allow-Headers: Content-Type\r\n"
           "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
           "%s"
           "Connection: close\r\n"
           "Content-Length: %zu\r\n\r\n",
           status, type, extra_hdrs ? extra_hdrs : "", body_len);
  size_t hlen = strlen(h);
  size_t sent = 0;
  while (sent < hlen) {
    int r = send(s, h + sent, (int)(hlen - sent), 0);
    if (r <= 0) return;
    sent += (size_t)r;
  }
  sent = 0;
  while (sent < body_len) {
    int r = send(s, body + sent, (int)(body_len - sent), 0);
    if (r <= 0) return;
    sent += (size_t)r;
  }
}

static void json_send(socket_t s, int code, const char *body) {
  const char *status =
      code == 200 ? "200 OK" :
      code == 400 ? "400 Bad Request" :
      code == 401 ? "401 Unauthorized" :
      code == 404 ? "404 Not Found" :
      "500 Internal Server Error";
  send_response_n(s, status, "application/json; charset=utf-8",
                  "Cache-Control: no-store\r\n", body, strlen(body));
}

static void json_error(socket_t s, int code, const char *msg) {
  StrBuf sb;
  if (!sb_init(&sb, 256)) {
    json_send(s, code, "{\"error\":\"Internal error\"}");
    return;
  }
  sb_append(&sb, "{\"error\":");
  sb_append_json_str(&sb, msg);
  sb_append(&sb, "}");
  json_send(s, code, sb.data);
  sb_free(&sb);
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

static void url_decode(const char *src, char *dst, size_t n) {
  size_t i = 0;
  while (*src && i + 1 < n) {
    if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
      int h = hex_val(src[1]), l = hex_val(src[2]);
      dst[i++] = (char)((h << 4) | l);
      src += 3;
    } else if (*src == '+') {
      dst[i++] = ' ';
      src++;
    } else {
      dst[i++] = *src++;
    }
  }
  dst[i] = '\0';
}

static int get_query_param(const char *query, const char *key, char *out, size_t n) {
  out[0] = '\0';
  if (!query || !*query) return 0;
  size_t klen = strlen(key);
  const char *p = query;
  while (*p) {
    const char *amp = strchr(p, '&');
    size_t seg_len = amp ? (size_t)(amp - p) : strlen(p);
    const char *eq = (const char *)memchr(p, '=', seg_len);
    if (eq) {
      size_t cur_klen = (size_t)(eq - p);
      if (cur_klen == klen && strncmp(p, key, klen) == 0) {
        size_t vlen = seg_len - cur_klen - 1;
        char raw[512];
        if (vlen >= sizeof(raw)) vlen = sizeof(raw) - 1;
        memcpy(raw, eq + 1, vlen);
        raw[vlen] = '\0';
        url_decode(raw, out, n);
        return 1;
      }
    }
    if (!amp) break;
    p = amp + 1;
  }
  return 0;
}

/* ---------- JSON Key Extractor ---------- */
static const char *parse_json_string_token(const char *p, char *out, size_t n) {
  if (*p != '"') return NULL;
  p++;
  size_t i = 0;
  while (*p && *p != '"') {
    char ch = *p++;
    if (ch == '\\' && *p) {
      char esc = *p++;
      switch (esc) {
        case '"': ch = '"'; break;
        case '\\': ch = '\\'; break;
        case '/': ch = '/'; break;
        case 'b': ch = '\b'; break;
        case 'f': ch = '\f'; break;
        case 'n': ch = '\n'; break;
        case 'r': ch = '\r'; break;
        case 't': ch = '\t'; break;
        default: ch = esc; break;
      }
    }
    if (out && i + 1 < n) out[i++] = ch;
  }
  if (out && n > 0) out[i] = '\0';
  if (*p == '"') p++;
  return p;
}

static void getstr(const char *j, const char *key, char *out, size_t n) {
  if (!out || n == 0) return;
  out[0] = '\0';
  if (!j || !key) return;
  const char *p = j;
  int depth = 0;
  while (*p) {
    while (*p && isspace((unsigned char)*p)) p++;
    if (!*p) break;
    if (*p == '{' || *p == '[') { depth++; p++; continue; }
    if (*p == '}' || *p == ']') { depth--; p++; continue; }
    if (*p == '"') {
      char tok[128];
      const char *after = parse_json_string_token(p, tok, sizeof(tok));
      const char *q = after;
      while (*q && isspace((unsigned char)*q)) q++;
      if (depth == 1 && *q == ':' && strcmp(tok, key) == 0) {
        q++;
        while (*q && isspace((unsigned char)*q)) q++;
        if (*q == '"') {
          parse_json_string_token(q, out, n);
        } else {
          size_t i = 0;
          while (*q && *q != ',' && *q != '}' && *q != ']' &&
                 !isspace((unsigned char)*q) && i + 1 < n) {
            out[i++] = *q++;
          }
          out[i] = '\0';
          if (!strcmp(out, "null")) out[0] = '\0';
        }
        return;
      }
      p = after;
      continue;
    }
    p++;
  }
}

static double getnum(const char *j, const char *k) {
  char b[80];
  getstr(j, k, b, sizeof(b));
  if (!b[0]) return 0.0;
  char *end = NULL;
  double val = strtod(b, &end);
  if (end == b || !isfinite(val)) return -1.0;
  return val;
}

/* ---------- SQLite Helpers & Initialization ---------- */
static void sql_exec(const char *q) {
  char *err = NULL;
  if (sqlite3_exec(db, q, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "SQLite error: %s\n", err ? err : "unknown");
    sqlite3_free(err);
  }
}

static void ensure_column(const char *table, const char *column, const char *definition) {
  char pragma[160];
  snprintf(pragma, sizeof(pragma), "PRAGMA table_info(%s)", table);
  sqlite3_stmt *st = NULL;
  int found = 0;
  if (sqlite3_prepare_v2(db, pragma, -1, &st, 0) == SQLITE_OK) {
    while (sqlite3_step(st) == SQLITE_ROW) {
      const unsigned char *name = sqlite3_column_text(st, 1);
      if (name && !strcmp((const char *)name, column)) {
        found = 1;
        break;
      }
    }
  }
  sqlite3_finalize(st);
  if (!found) {
    char q[320];
    snprintf(q, sizeof(q), "ALTER TABLE %s ADD COLUMN %s %s", table, column, definition);
    sql_exec(q);
  }
}

static void add_tx(const char *acct, const char *type, const char *details,
                   double amt, double balance_after) {
  char ts[32];
  now_local(ts, sizeof(ts));
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(
          db,
          "INSERT INTO transactions(account,type,details,amount,balance_after,created_at) "
          "VALUES(?,?,?,?,?,?)",
          -1, &st, 0) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, type, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, details ? details : "", -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 4, amt);
    sqlite3_bind_double(st, 5, balance_after);
    sqlite3_bind_text(st, 6, ts, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
  }
  sqlite3_finalize(st);
}

static void seed_demo_account(const char *acct, const char *pin, const char *name,
                              const char *addr, const char *phone, double bal,
                              const char *email, const char *dob, const char *kind) {
  char ts[32];
  now_local(ts, sizeof(ts));
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(
          db,
          "INSERT OR IGNORE INTO accounts"
          "(account,pin,name,address,phone,balance,email,dob,account_type,created_at) "
          "VALUES(?,?,?,?,?,?,?,?,?,?)",
          -1, &st, 0) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, pin, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, addr, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, phone, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 6, bal);
    sqlite3_bind_text(st, 7, email, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 8, dob, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 9, kind, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 10, ts, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db) > 0 && bal > 0) {
      add_tx(acct, "Deposit", "Opening Deposit", bal, bal);
    }
  }
  sqlite3_finalize(st);
}

static void init_db(void) {
  char db_path[1200];
  snprintf(db_path, sizeof(db_path), "%s/assfb.db", g_base_dir);
  if (sqlite3_open(db_path, &db) != SQLITE_OK) {
    fprintf(stderr, "Failed to open SQLite database at %s: %s\n", db_path, sqlite3_errmsg(db));
    exit(1);
  }
  sqlite3_busy_timeout(db, 3000);
  sql_exec("PRAGMA foreign_keys=ON;");

  sql_exec(
      "CREATE TABLE IF NOT EXISTS accounts("
      "account TEXT PRIMARY KEY,"
      "pin TEXT NOT NULL,"
      "name TEXT NOT NULL,"
      "address TEXT NOT NULL,"
      "phone TEXT DEFAULT '',"
      "balance REAL NOT NULL DEFAULT 0,"
      "email TEXT DEFAULT '',"
      "dob TEXT DEFAULT '',"
      "account_type TEXT DEFAULT 'Savings',"
      "created_at TEXT DEFAULT (datetime('now','localtime'))"
      ");");
  ensure_column("accounts", "email", "TEXT DEFAULT ''");
  ensure_column("accounts", "dob", "TEXT DEFAULT ''");
  ensure_column("accounts", "account_type", "TEXT DEFAULT 'Savings'");
  ensure_column("accounts", "created_at", "TEXT DEFAULT ''");
  sql_exec("UPDATE accounts SET created_at=datetime('now','localtime') WHERE created_at IS NULL OR created_at='';");
  sql_exec("UPDATE accounts SET account_type='Savings' WHERE account_type IS NULL OR TRIM(account_type)='';");

  sql_exec(
      "CREATE TABLE IF NOT EXISTS transactions("
      "id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "account TEXT NOT NULL,"
      "type TEXT NOT NULL,"
      "details TEXT DEFAULT '',"
      "amount REAL NOT NULL,"
      "balance_after REAL,"
      "created_at TEXT DEFAULT (datetime('now','localtime'))"
      ");");
  ensure_column("transactions", "balance_after", "REAL");

  sql_exec(
      "CREATE TABLE IF NOT EXISTS admin("
      "id INTEGER PRIMARY KEY AUTOINCREMENT,"
      "admin_id TEXT UNIQUE NOT NULL,"
      "pin TEXT NOT NULL,"
      "name TEXT NOT NULL,"
      "address TEXT NOT NULL,"
      "position TEXT NOT NULL,"
      "bank_name TEXT NOT NULL DEFAULT 'ASSFB',"
      "created_at TEXT DEFAULT (datetime('now','localtime'))"
      ");");
  /* Migrate legacy single-admin schema (CHECK(id=1)) if present */
  {
    sqlite3_stmt *mst = NULL;
    int needs_migrate = 0;
    if (sqlite3_prepare_v2(db, "SELECT sql FROM sqlite_master WHERE type='table' AND name='admin'", -1, &mst, 0) == SQLITE_OK) {
      if (sqlite3_step(mst) == SQLITE_ROW) {
        const char *ddl = col_str(mst, 0, "");
        if (strstr(ddl, "CHECK") != NULL) needs_migrate = 1;
      }
    }
    sqlite3_finalize(mst);
    if (needs_migrate) {
      sql_exec("BEGIN IMMEDIATE");
      sql_exec(
          "CREATE TABLE admin_new("
          "id INTEGER PRIMARY KEY AUTOINCREMENT,"
          "admin_id TEXT UNIQUE NOT NULL,"
          "pin TEXT NOT NULL,"
          "name TEXT NOT NULL,"
          "address TEXT NOT NULL,"
          "position TEXT NOT NULL,"
          "bank_name TEXT NOT NULL DEFAULT 'ASSFB',"
          "created_at TEXT DEFAULT (datetime('now','localtime'))"
          ");");
      sql_exec(
          "INSERT OR IGNORE INTO admin_new(id,admin_id,pin,name,address,position,bank_name,created_at) "
          "SELECT id,COALESCE(NULLIF(TRIM(admin_id),''),'admin'),pin,name,address,position,"
          "COALESCE(NULLIF(TRIM(bank_name),''),'ASSFB'),datetime('now','localtime') FROM admin;");
      sql_exec("DROP TABLE admin;");
      sql_exec("ALTER TABLE admin_new RENAME TO admin;");
      sql_exec("COMMIT");
    }
  }
  ensure_column("admin", "admin_id", "TEXT DEFAULT 'admin'");
  ensure_column("admin", "created_at", "TEXT DEFAULT ''");
  sql_exec("UPDATE admin SET admin_id='admin' WHERE admin_id IS NULL OR TRIM(admin_id)='';");
  sql_exec("UPDATE admin SET created_at=datetime('now','localtime') WHERE created_at IS NULL OR created_at='';");

  seed_demo_account("10010001", "1234", "Rahul Sharma", "12 Park Street, Kolkata",
                    "9876543210", 25000.00, "rahul.sharma@assfb.in", "1998-05-14", "Savings");
  seed_demo_account("10010002", "2222", "Priya Das", "Salt Lake, Kolkata",
                    "9876501234", 18000.00, "priya.das@assfb.in", "2000-09-22", "Savings");

  {
    sqlite3_stmt *cst = NULL;
    int admin_cnt = 0;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM admin", -1, &cst, 0) == SQLITE_OK) {
      if (sqlite3_step(cst) == SQLITE_ROW) admin_cnt = sqlite3_column_int(cst, 0);
    }
    sqlite3_finalize(cst);
    if (admin_cnt == 0) {
      char ts[32];
      now_local(ts, sizeof(ts));
      sqlite3_stmt *ast = NULL;
      if (sqlite3_prepare_v2(
              db,
              "INSERT INTO admin(admin_id,pin,name,address,position,bank_name,created_at) "
              "VALUES('admin','9999','ASSFB Administrator','Head Office, Kolkata','Branch Manager','ASSFB',?)",
              -1, &ast, 0) == SQLITE_OK) {
        sqlite3_bind_text(ast, 1, ts, -1, SQLITE_TRANSIENT);
        sqlite3_step(ast);
      }
      sqlite3_finalize(ast);
    }
  }

  printf("SQLite database ready: %s\n", db_path);
}

/* ---------- Static Frontend File Serving ---------- */
static int try_serve_file(socket_t s, const char *rel_file, const char *content_type) {
  char candidates[3][1200];
  snprintf(candidates[0], sizeof(candidates[0]), "%s/../frontend/%s", g_base_dir, rel_file);
  snprintf(candidates[1], sizeof(candidates[1]), "%s/frontend/%s", g_base_dir, rel_file);
  snprintf(candidates[2], sizeof(candidates[2]), "frontend/%s", rel_file);

  FILE *fp = NULL;
  for (int i = 0; i < 3; i++) {
    fp = fopen(candidates[i], "rb");
    if (fp) break;
  }
  if (!fp) return 0;

  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if (sz < 0 || sz > 2 * 1024 * 1024) {
    fclose(fp);
    return 0;
  }
  char *buf = (char *)malloc((size_t)sz + 1);
  if (!buf) {
    fclose(fp);
    return 0;
  }
  size_t read_n = fread(buf, 1, (size_t)sz, fp);
  fclose(fp);
  send_response_n(s, "200 OK", content_type, "Cache-Control: no-cache\r\n", buf, read_n);
  free(buf);
  return 1;
}

/* ---------- API Route Handler ---------- */
static void route(socket_t s, const char *method, const char *raw_path, const char *body) {
  if (!strcmp(method, "OPTIONS")) {
    json_send(s, 200, "{}");
    return;
  }

  char path[512] = "";
  const char *query = "";
  const char *qmark = strchr(raw_path, '?');
  if (qmark) {
    size_t plen = (size_t)(qmark - raw_path);
    if (plen >= sizeof(path)) plen = sizeof(path) - 1;
    memcpy(path, raw_path, plen);
    path[plen] = '\0';
    query = qmark + 1;
  } else {
    snprintf(path, sizeof(path), "%s", raw_path);
  }

  /* Static frontend routes */
  if (!strcmp(method, "GET")) {
    if (!strcmp(path, "/") || !strcmp(path, "/index.html")) {
      if (try_serve_file(s, "index.html", "text/html; charset=utf-8")) return;
    } else if (!strcmp(path, "/style.css")) {
      if (try_serve_file(s, "style.css", "text/css; charset=utf-8")) return;
    } else if (!strcmp(path, "/app.js")) {
      if (try_serve_file(s, "app.js", "application/javascript; charset=utf-8")) return;
    }
  }

  /* Public bank metadata */
  if (!strcmp(path, "/api/bank") && !strcmp(method, "GET")) {
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "SELECT bank_name FROM admin ORDER BY id LIMIT 1", -1, &st, 0);
    StrBuf sb;
    sb_init(&sb, 256);
    sb_append(&sb, "{\"bank_name\":");
    if (sqlite3_step(st) == SQLITE_ROW) sb_append_json_str(&sb, col_str(st, 0, "ASSFB"));
    else sb_append_json_str(&sb, "ASSFB");
    sb_append(&sb, "}");
    sqlite3_finalize(st);
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Login (Account holder or Admin) */
  if (!strcmp(path, "/api/login") && !strcmp(method, "POST")) {
    char a[100], p[100], is_adm[20];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "pin", p, sizeof(p));
    getstr(body, "admin", is_adm, sizeof(is_adm));
    trim_inplace(a);
    trim_inplace(p);

    if (!strcmp(is_adm, "true")) {
      sqlite3_stmt *st = NULL;
      sqlite3_prepare_v2(
          db,
          "SELECT id, admin_id, name, address, position, bank_name FROM admin WHERE admin_id=? AND pin=?",
          -1, &st, 0);
      sqlite3_bind_text(st, 1, a, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(st, 2, p, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(st) == SQLITE_ROW) {
        StrBuf sb;
        sb_init(&sb, 512);
        sb_appendf(&sb, "{\"role\":\"admin\",\"id\":%d,\"admin_id\":", sqlite3_column_int(st, 0));
        sb_append_json_str(&sb, col_str(st, 1, "admin"));
        sb_append(&sb, ",\"name\":");
        sb_append_json_str(&sb, col_str(st, 2, "Administrator"));
        sb_append(&sb, ",\"address\":");
        sb_append_json_str(&sb, col_str(st, 3, ""));
        sb_append(&sb, ",\"position\":");
        sb_append_json_str(&sb, col_str(st, 4, "Branch Manager"));
        sb_append(&sb, ",\"bank_name\":");
        sb_append_json_str(&sb, col_str(st, 5, "ASSFB"));
        sb_append(&sb, "}");
        sqlite3_finalize(st);
        json_send(s, 200, sb.data);
        sb_free(&sb);
      } else {
        sqlite3_finalize(st);
        json_error(s, 401, "Invalid administrator ID or PIN");
      }
      return;
    }

    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "SELECT account, name FROM accounts WHERE account=? AND pin=?", -1, &st, 0);
    sqlite3_bind_text(st, 1, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, p, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW) {
      StrBuf sb;
      sb_init(&sb, 256);
      sb_append(&sb, "{\"role\":\"customer\",\"account\":");
      sb_append_json_str(&sb, col_str(st, 0, a));
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 1, ""));
      sb_append(&sb, "}");
      sqlite3_finalize(st);
      json_send(s, 200, sb.data);
      sb_free(&sb);
    } else {
      sqlite3_finalize(st);
      json_error(s, 401, "Invalid account number or PIN");
    }
    return;
  }

  /* Account details & balance enquiry */
  if (!strcmp(path, "/api/account") && !strcmp(method, "GET")) {
    char acct[100];
    if (!get_query_param(query, "account", acct, sizeof(acct)) || !acct[0]) {
      json_error(s, 400, "Missing account");
      return;
    }
    char bank_name[120] = "ASSFB";
    sqlite3_stmt *bst = NULL;
    if (sqlite3_prepare_v2(db, "SELECT bank_name FROM admin ORDER BY id LIMIT 1", -1, &bst, 0) == SQLITE_OK) {
      if (sqlite3_step(bst) == SQLITE_ROW) {
        snprintf(bank_name, sizeof(bank_name), "%s", col_str(bst, 0, "ASSFB"));
      }
    }
    sqlite3_finalize(bst);

    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(
        db,
        "SELECT name,balance,address,phone,email,dob,account_type,created_at "
        "FROM accounts WHERE account=?",
        -1, &st, 0);
    sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW) {
      StrBuf sb;
      sb_init(&sb, 1024);
      sb_append(&sb, "{\"account\":");
      sb_append_json_str(&sb, acct);
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 0, ""));
      sb_appendf(&sb, ",\"balance\":%.2f", sqlite3_column_double(st, 1));
      sb_append(&sb, ",\"address\":");
      sb_append_json_str(&sb, col_str(st, 2, ""));
      sb_append(&sb, ",\"phone\":");
      sb_append_json_str(&sb, col_str(st, 3, ""));
      sb_append(&sb, ",\"email\":");
      sb_append_json_str(&sb, col_str(st, 4, ""));
      sb_append(&sb, ",\"dob\":");
      sb_append_json_str(&sb, col_str(st, 5, ""));
      sb_append(&sb, ",\"account_type\":");
      sb_append_json_str(&sb, col_str(st, 6, "Savings"));
      sb_append(&sb, ",\"created_at\":");
      sb_append_json_str(&sb, col_str(st, 7, ""));
      sb_append(&sb, ",\"bank_name\":");
      sb_append_json_str(&sb, bank_name);
      sb_append(&sb, "}");
      sqlite3_finalize(st);
      json_send(s, 200, sb.data);
      sb_free(&sb);
    } else {
      sqlite3_finalize(st);
      json_error(s, 404, "Account not found");
    }
    return;
  }

  /* Mini Statement & Date-wise Transaction History */
  if (!strcmp(path, "/api/transactions") && !strcmp(method, "GET")) {
    char acct[100], from_d[32], to_d[32], single_d[32], lim_s[20];
    get_query_param(query, "account", acct, sizeof(acct));
    get_query_param(query, "from", from_d, sizeof(from_d));
    get_query_param(query, "to", to_d, sizeof(to_d));
    get_query_param(query, "date", single_d, sizeof(single_d));
    get_query_param(query, "limit", lim_s, sizeof(lim_s));
    if (!acct[0]) {
      json_error(s, 400, "Missing account");
      return;
    }
    if (!from_d[0] && single_d[0]) {
      snprintf(from_d, sizeof(from_d), "%s", single_d);
      snprintf(to_d, sizeof(to_d), "%s", single_d);
    } else if (from_d[0] && !to_d[0]) {
      snprintf(to_d, sizeof(to_d), "%s", from_d);
    } else if (!from_d[0] && to_d[0]) {
      snprintf(from_d, sizeof(from_d), "%s", to_d);
    }
    if (from_d[0] && to_d[0] && strcmp(from_d, to_d) > 0) {
      json_error(s, 400, "From date cannot be after To date");
      return;
    }

    int limit = atoi(lim_s);
    if (limit <= 0 || limit > 500) limit = 200;

    sqlite3_stmt *st = NULL;
    if (from_d[0]) {
      sqlite3_prepare_v2(
          db,
          "SELECT id,type,details,amount,balance_after,created_at FROM transactions "
          "WHERE account=? AND substr(created_at,1,10) BETWEEN ? AND ? "
          "ORDER BY id DESC LIMIT ?",
          -1, &st, 0);
      sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(st, 2, from_d, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(st, 3, to_d, -1, SQLITE_TRANSIENT);
      sqlite3_bind_int(st, 4, limit);
    } else {
      sqlite3_prepare_v2(
          db,
          "SELECT id,type,details,amount,balance_after,created_at FROM transactions "
          "WHERE account=? ORDER BY id DESC LIMIT ?",
          -1, &st, 0);
      sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
      sqlite3_bind_int(st, 2, limit);
    }

    StrBuf sb;
    sb_init(&sb, 4096);
    sb_append(&sb, "{\"transactions\":[");
    int first = 1;
    while (sqlite3_step(st) == SQLITE_ROW) {
      if (!first) sb_append(&sb, ",");
      first = 0;
      sb_appendf(&sb, "{\"id\":%d,\"type\":", sqlite3_column_int(st, 0));
      sb_append_json_str(&sb, col_str(st, 1, ""));
      sb_append(&sb, ",\"details\":");
      sb_append_json_str(&sb, col_str(st, 2, ""));
      sb_appendf(&sb, ",\"amount\":%.2f", sqlite3_column_double(st, 3));
      if (sqlite3_column_type(st, 4) != SQLITE_NULL) {
        sb_appendf(&sb, ",\"balance_after\":%.2f", sqlite3_column_double(st, 4));
      } else {
        sb_append(&sb, ",\"balance_after\":null");
      }
      sb_append(&sb, ",\"created_at\":");
      sb_append_json_str(&sb, col_str(st, 5, ""));
      sb_append(&sb, "}");
    }
    sb_append(&sb, "]}");
    sqlite3_finalize(st);
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Deposit, Withdrawal & Fund Transfer */
  if (!strcmp(path, "/api/transaction") && !strcmp(method, "POST")) {
    char a[100], type[40], to[100];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "type", type, sizeof(type));
    getstr(body, "to_account", to, sizeof(to));
    trim_inplace(a);
    trim_inplace(type);
    trim_inplace(to);
    double amount = getnum(body, "amount");
    if (!a[0] || amount <= 0 || amount > 10000000.0) {
      json_error(s, 400, "Enter a valid amount (between ₹1 and ₹1,00,00,000)");
      return;
    }

    sql_exec("BEGIN IMMEDIATE");
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "SELECT balance FROM accounts WHERE account=?", -1, &st, 0);
    sqlite3_bind_text(st, 1, a, -1, SQLITE_TRANSIENT);
    double bal = -1.0;
    if (sqlite3_step(st) == SQLITE_ROW) bal = sqlite3_column_double(st, 0);
    sqlite3_finalize(st);

    if (bal < 0) {
      sql_exec("ROLLBACK");
      json_error(s, 404, "Account not found");
      return;
    }
    if ((!strcmp(type, "withdraw") || !strcmp(type, "transfer")) && bal + 1e-9 < amount) {
      sql_exec("ROLLBACK");
      json_error(s, 400, "Insufficient balance");
      return;
    }

    double new_bal = bal;
    const char *msg = "Transaction completed successfully";
    const char *tx_type = "Transaction";
    char tx_details[220] = "";
    double tx_amount = amount;

    if (!strcmp(type, "deposit")) {
      new_bal = bal + amount;
      sqlite3_prepare_v2(db, "UPDATE accounts SET balance=balance+? WHERE account=?", -1, &st, 0);
      sqlite3_bind_double(st, 1, amount);
      sqlite3_bind_text(st, 2, a, -1, SQLITE_TRANSIENT);
      sqlite3_step(st);
      sqlite3_finalize(st);
      tx_type = "Deposit";
      snprintf(tx_details, sizeof(tx_details), "Cash deposit");
      tx_amount = amount;
      add_tx(a, tx_type, tx_details, tx_amount, new_bal);
      msg = "Cash deposited successfully";
    } else if (!strcmp(type, "withdraw")) {
      new_bal = bal - amount;
      sqlite3_prepare_v2(db, "UPDATE accounts SET balance=balance-? WHERE account=?", -1, &st, 0);
      sqlite3_bind_double(st, 1, amount);
      sqlite3_bind_text(st, 2, a, -1, SQLITE_TRANSIENT);
      sqlite3_step(st);
      sqlite3_finalize(st);
      tx_type = "Withdrawal";
      snprintf(tx_details, sizeof(tx_details), "Cash withdrawal");
      tx_amount = -amount;
      add_tx(a, tx_type, tx_details, tx_amount, new_bal);
      msg = "Cash withdrawn successfully";
    } else if (!strcmp(type, "transfer")) {
      if (!to[0]) {
        sql_exec("ROLLBACK");
        json_error(s, 400, "Enter beneficiary account number");
        return;
      }
      if (!strcmp(a, to)) {
        sql_exec("ROLLBACK");
        json_error(s, 400, "Cannot transfer to your own account");
        return;
      }
      sqlite3_prepare_v2(db, "SELECT balance, name FROM accounts WHERE account=?", -1, &st, 0);
      sqlite3_bind_text(st, 1, to, -1, SQLITE_TRANSIENT);
      double to_bal = -1.0;
      char to_name[200] = "";
      if (sqlite3_step(st) == SQLITE_ROW) {
        to_bal = sqlite3_column_double(st, 0);
        snprintf(to_name, sizeof(to_name), "%s", col_str(st, 1, ""));
      }
      sqlite3_finalize(st);
      if (to_bal < 0) {
        sql_exec("ROLLBACK");
        json_error(s, 404, "Beneficiary account not found");
        return;
      }

      new_bal = bal - amount;
      double new_to_bal = to_bal + amount;

      sqlite3_prepare_v2(db, "UPDATE accounts SET balance=balance-? WHERE account=?", -1, &st, 0);
      sqlite3_bind_double(st, 1, amount);
      sqlite3_bind_text(st, 2, a, -1, SQLITE_TRANSIENT);
      sqlite3_step(st);
      sqlite3_finalize(st);

      sqlite3_prepare_v2(db, "UPDATE accounts SET balance=balance+? WHERE account=?", -1, &st, 0);
      sqlite3_bind_double(st, 1, amount);
      sqlite3_bind_text(st, 2, to, -1, SQLITE_TRANSIENT);
      sqlite3_step(st);
      sqlite3_finalize(st);

      tx_type = "Transfer";
      if (to_name[0]) snprintf(tx_details, sizeof(tx_details), "Transfer to %s (%s)", to, to_name);
      else snprintf(tx_details, sizeof(tx_details), "Transfer to %s", to);
      tx_amount = -amount;
      add_tx(a, tx_type, tx_details, tx_amount, new_bal);

      char rdesc[220];
      snprintf(rdesc, sizeof(rdesc), "Transfer from %s", a);
      add_tx(to, "Transfer", rdesc, amount, new_to_bal);
      msg = "Fund transfer completed successfully";
    } else {
      sql_exec("ROLLBACK");
      json_error(s, 400, "Unknown transaction type");
      return;
    }

    /* Fetch the transaction row we just inserted for receipt generation */
    sqlite3_int64 last_id = 0;
    char ts[32] = "";
    sqlite3_prepare_v2(
        db,
        "SELECT id, created_at FROM transactions WHERE account=? ORDER BY id DESC LIMIT 1",
        -1, &st, 0);
    sqlite3_bind_text(st, 1, a, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW) {
      last_id = sqlite3_column_int64(st, 0);
      snprintf(ts, sizeof(ts), "%s", col_str(st, 1, ""));
    }
    sqlite3_finalize(st);
    sql_exec("COMMIT");

    StrBuf sb;
    sb_init(&sb, 512);
    sb_append(&sb, "{\"message\":");
    sb_append_json_str(&sb, msg);
    sb_appendf(&sb, ",\"balance\":%.2f", new_bal);
    sb_appendf(&sb, ",\"transaction\":{\"id\":%lld,\"type\":", (long long)last_id);
    sb_append_json_str(&sb, tx_type);
    sb_append(&sb, ",\"details\":");
    sb_append_json_str(&sb, tx_details);
    sb_appendf(&sb, ",\"amount\":%.2f,\"balance_after\":%.2f,\"created_at\":", tx_amount, new_bal);
    sb_append_json_str(&sb, ts);
    sb_append(&sb, "}}");
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Beneficiary verification */
  if (!strcmp(path, "/api/beneficiary") && !strcmp(method, "GET")) {
    char acct[100];
    if (!get_query_param(query, "account", acct, sizeof(acct)) || !acct[0]) {
      json_error(s, 400, "Enter an account number");
      return;
    }
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "SELECT account,name FROM accounts WHERE account=?", -1, &st, 0);
    sqlite3_bind_text(st, 1, acct, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW) {
      StrBuf sb;
      sb_init(&sb, 256);
      sb_append(&sb, "{\"account\":");
      sb_append_json_str(&sb, col_str(st, 0, acct));
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 1, ""));
      sb_append(&sb, "}");
      sqlite3_finalize(st);
      json_send(s, 200, sb.data);
      sb_free(&sb);
    } else {
      sqlite3_finalize(st);
      json_error(s, 404, "Beneficiary account not found");
    }
    return;
  }

  /* Update customer contact details */
  if (!strcmp(path, "/api/customer/profile") && !strcmp(method, "POST")) {
    char a[100], ph[80], em[180];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "phone", ph, sizeof(ph));
    getstr(body, "email", em, sizeof(em));
    trim_inplace(a);
    trim_inplace(ph);
    trim_inplace(em);
    if (!a[0] || (!ph[0] && !em[0])) {
      json_error(s, 400, "Enter a mobile number or email address");
      return;
    }
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "UPDATE accounts SET phone=?,email=? WHERE account=?", -1, &st, 0);
    sqlite3_bind_text(st, 1, ph, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, em, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, a, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    int changes = sqlite3_changes(db);
    sqlite3_finalize(st);
    if (changes) json_send(s, 200, "{\"message\":\"Contact details updated successfully\"}");
    else json_error(s, 404, "Account not found");
    return;
  }

  /* Change customer ATM PIN */
  if (!strcmp(path, "/api/customer/change-pin") && !strcmp(method, "POST")) {
    char a[100], oldp[30], newp[30];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "old_pin", oldp, sizeof(oldp));
    getstr(body, "new_pin", newp, sizeof(newp));
    trim_inplace(a);
    trim_inplace(oldp);
    trim_inplace(newp);
    if (!is_valid_pin(newp)) {
      json_error(s, 400, "New PIN must be exactly 4 digits");
      return;
    }
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(db, "UPDATE accounts SET pin=? WHERE account=? AND pin=?", -1, &st, 0);
    sqlite3_bind_text(st, 1, newp, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, oldp, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    int changes = sqlite3_changes(db);
    sqlite3_finalize(st);
    if (changes) json_send(s, 200, "{\"message\":\"ATM PIN changed successfully\"}");
    else json_error(s, 401, "Current PIN is incorrect");
    return;
  }

  /* Admin: View all registered account holders */
  if (!strcmp(path, "/api/admin/accounts") && !strcmp(method, "GET")) {
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(
        db,
        "SELECT account,name,address,phone,email,dob,account_type,balance,created_at "
        "FROM accounts ORDER BY account",
        -1, &st, 0);
    StrBuf sb;
    sb_init(&sb, 4096);
    sb_append(&sb, "{\"accounts\":[");
    int first = 1;
    while (sqlite3_step(st) == SQLITE_ROW) {
      if (!first) sb_append(&sb, ",");
      first = 0;
      sb_append(&sb, "{\"account\":");
      sb_append_json_str(&sb, col_str(st, 0, ""));
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 1, ""));
      sb_append(&sb, ",\"address\":");
      sb_append_json_str(&sb, col_str(st, 2, ""));
      sb_append(&sb, ",\"phone\":");
      sb_append_json_str(&sb, col_str(st, 3, ""));
      sb_append(&sb, ",\"email\":");
      sb_append_json_str(&sb, col_str(st, 4, ""));
      sb_append(&sb, ",\"dob\":");
      sb_append_json_str(&sb, col_str(st, 5, ""));
      sb_append(&sb, ",\"account_type\":");
      sb_append_json_str(&sb, col_str(st, 6, "Savings"));
      sb_appendf(&sb, ",\"balance\":%.2f", sqlite3_column_double(st, 7));
      sb_append(&sb, ",\"created_at\":");
      sb_append_json_str(&sb, col_str(st, 8, ""));
      sb_append(&sb, "}");
    }
    sb_append(&sb, "]}");
    sqlite3_finalize(st);
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Admin: Open new bank account */
  if (!strcmp(path, "/api/admin/create-account") && !strcmp(method, "POST")) {
    char a[100], pin[30], n[200], ad[300], ph[80], em[180], dob[40], kind[60], init_s[40];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "pin", pin, sizeof(pin));
    getstr(body, "name", n, sizeof(n));
    getstr(body, "address", ad, sizeof(ad));
    getstr(body, "phone", ph, sizeof(ph));
    getstr(body, "email", em, sizeof(em));
    getstr(body, "dob", dob, sizeof(dob));
    getstr(body, "account_type", kind, sizeof(kind));
    getstr(body, "initial_balance", init_s, sizeof(init_s));
    trim_inplace(a);
    trim_inplace(pin);
    trim_inplace(n);
    trim_inplace(ad);
    trim_inplace(ph);
    trim_inplace(em);
    trim_inplace(dob);
    trim_inplace(kind);
    if (!kind[0]) snprintf(kind, sizeof(kind), "Savings");

    if (!is_valid_id(a, 4, 30) || !is_valid_pin(pin) || !n[0] || !ad[0]) {
      json_error(s, 400, "Account number (4-30 chars, no spaces), 4-digit PIN, name and address are required");
      return;
    }
    if (!is_valid_account_type(kind)) {
      json_error(s, 400, "Account type must be Savings, Current, or Student");
      return;
    }
    double init_bal = 0.0;
    if (init_s[0]) {
      char *end = NULL;
      init_bal = strtod(init_s, &end);
      if (end == init_s || !isfinite(init_bal) || init_bal < 0 || init_bal > 10000000.0) {
        json_error(s, 400, "Initial deposit must be between ₹0 and ₹1,00,00,000");
        return;
      }
    }

    char ts[32];
    now_local(ts, sizeof(ts));
    sql_exec("BEGIN IMMEDIATE");
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(
        db,
        "INSERT INTO accounts(account,pin,name,address,phone,balance,email,dob,account_type,created_at) "
        "VALUES(?,?,?,?,?,?,?,?,?,?)",
        -1, &st, 0);
    sqlite3_bind_text(st, 1, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, pin, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, n, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, ad, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, ph, -1, SQLITE_TRANSIENT);
    sqlite3_bind_double(st, 6, init_bal);
    sqlite3_bind_text(st, 7, em, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 8, dob, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 9, kind, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 10, ts, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc == SQLITE_DONE) {
      if (init_bal > 0) add_tx(a, "Deposit", "Opening Deposit", init_bal, init_bal);
      sql_exec("COMMIT");
      json_send(s, 200, "{\"message\":\"New bank account opened successfully\"}");
    } else {
      sql_exec("ROLLBACK");
      json_error(s, 400, "Could not create account. Account number may already exist.");
    }
    return;
  }

  /* Admin: Get admin profile & credentials metadata */
  if (!strcmp(path, "/api/admin/profile") && !strcmp(method, "GET")) {
    char id_s[32];
    get_query_param(query, "id", id_s, sizeof(id_s));
    int target_id = atoi(id_s);
    sqlite3_stmt *st = NULL;
    if (target_id > 0) {
      sqlite3_prepare_v2(db, "SELECT id,admin_id,name,address,position,bank_name FROM admin WHERE id=?", -1, &st, 0);
      sqlite3_bind_int(st, 1, target_id);
    } else {
      sqlite3_prepare_v2(db, "SELECT id,admin_id,name,address,position,bank_name FROM admin ORDER BY id LIMIT 1", -1, &st, 0);
    }
    StrBuf sb;
    sb_init(&sb, 512);
    if (sqlite3_step(st) == SQLITE_ROW) {
      sb_appendf(&sb, "{\"id\":%d,\"admin_id\":", sqlite3_column_int(st, 0));
      sb_append_json_str(&sb, col_str(st, 1, "admin"));
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 2, ""));
      sb_append(&sb, ",\"address\":");
      sb_append_json_str(&sb, col_str(st, 3, ""));
      sb_append(&sb, ",\"position\":");
      sb_append_json_str(&sb, col_str(st, 4, ""));
      sb_append(&sb, ",\"bank_name\":");
      sb_append_json_str(&sb, col_str(st, 5, "ASSFB"));
      sb_append(&sb, "}");
    } else {
      sb_append(&sb, "{\"id\":1,\"admin_id\":\"admin\",\"name\":\"ASSFB Administrator\",\"address\":\"\",\"position\":\"Branch Manager\",\"bank_name\":\"ASSFB\"}");
    }
    sqlite3_finalize(st);
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Admin: Edit admin name, address, position, bank name, admin ID and PIN */
  if (!strcmp(path, "/api/admin/profile") && !strcmp(method, "POST")) {
    char id_s[32], aid[60], pin[30], n[200], a[300], p[150], b[100];
    getstr(body, "id", id_s, sizeof(id_s));
    getstr(body, "admin_id", aid, sizeof(aid));
    getstr(body, "pin", pin, sizeof(pin));
    getstr(body, "name", n, sizeof(n));
    getstr(body, "address", a, sizeof(a));
    getstr(body, "position", p, sizeof(p));
    getstr(body, "bank_name", b, sizeof(b));
    trim_inplace(id_s);
    trim_inplace(aid);
    trim_inplace(pin);
    trim_inplace(n);
    trim_inplace(a);
    trim_inplace(p);
    trim_inplace(b);

    if (!is_valid_id(aid, 2, 40) || !n[0] || !a[0] || !p[0] || !b[0]) {
      json_error(s, 400, "Admin ID (2-40 chars, no spaces), name, address, position and bank name are required");
      return;
    }
    if (pin[0] && !is_valid_pin(pin)) {
      json_error(s, 400, "New Admin PIN must be exactly 4 digits");
      return;
    }

    int target_id = atoi(id_s);
    if (target_id <= 0) {
      sqlite3_stmt *fst = NULL;
      if (sqlite3_prepare_v2(db, "SELECT id FROM admin ORDER BY id LIMIT 1", -1, &fst, 0) == SQLITE_OK) {
        if (sqlite3_step(fst) == SQLITE_ROW) target_id = sqlite3_column_int(fst, 0);
      }
      sqlite3_finalize(fst);
      if (target_id <= 0) target_id = 1;
    }

    sqlite3_stmt *st = NULL;
    const char *q = pin[0]
        ? "UPDATE admin SET admin_id=?,name=?,address=?,position=?,bank_name=?,pin=? WHERE id=?"
        : "UPDATE admin SET admin_id=?,name=?,address=?,position=?,bank_name=? WHERE id=?";
    sqlite3_prepare_v2(db, q, -1, &st, 0);
    sqlite3_bind_text(st, 1, aid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, n, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, p, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, b, -1, SQLITE_TRANSIENT);
    if (pin[0]) {
      sqlite3_bind_text(st, 6, pin, -1, SQLITE_TRANSIENT);
      sqlite3_bind_int(st, 7, target_id);
    } else {
      sqlite3_bind_int(st, 6, target_id);
    }
    int rc = sqlite3_step(st);
    int changes = sqlite3_changes(db);
    sqlite3_finalize(st);

    if (rc == SQLITE_CONSTRAINT || rc == SQLITE_CONSTRAINT_UNIQUE) {
      json_error(s, 400, "Admin Login ID is already used by another administrator");
      return;
    }
    if (rc != SQLITE_DONE || changes == 0) {
      json_error(s, 404, "Administrator record not found");
      return;
    }

    sqlite3_stmt *bst = NULL;
    if (sqlite3_prepare_v2(db, "UPDATE admin SET bank_name=?", -1, &bst, 0) == SQLITE_OK) {
      sqlite3_bind_text(bst, 1, b, -1, SQLITE_TRANSIENT);
      sqlite3_step(bst);
    }
    sqlite3_finalize(bst);

    StrBuf sb;
    sb_init(&sb, 384);
    sb_append(&sb, "{\"message\":");
    sb_append_json_str(&sb, pin[0]
        ? "Admin profile, ID and PIN updated successfully"
        : "Admin profile and ID updated successfully");
    sb_appendf(&sb, ",\"id\":%d,\"admin_id\":", target_id);
    sb_append_json_str(&sb, aid);
    sb_append(&sb, ",\"name\":");
    sb_append_json_str(&sb, n);
    sb_append(&sb, ",\"address\":");
    sb_append_json_str(&sb, a);
    sb_append(&sb, ",\"position\":");
    sb_append_json_str(&sb, p);
    sb_append(&sb, ",\"bank_name\":");
    sb_append_json_str(&sb, b);
    sb_append(&sb, "}");
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Admin: List all administrators */
  if (!strcmp(path, "/api/admin/admins") && !strcmp(method, "GET")) {
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(
        db,
        "SELECT id,admin_id,name,address,position,bank_name,created_at FROM admin ORDER BY id ASC",
        -1, &st, 0);
    StrBuf sb;
    sb_init(&sb, 2048);
    sb_append(&sb, "{\"admins\":[");
    int first = 1;
    while (sqlite3_step(st) == SQLITE_ROW) {
      if (!first) sb_append(&sb, ",");
      first = 0;
      sb_appendf(&sb, "{\"id\":%d,\"admin_id\":", sqlite3_column_int(st, 0));
      sb_append_json_str(&sb, col_str(st, 1, ""));
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, col_str(st, 2, ""));
      sb_append(&sb, ",\"address\":");
      sb_append_json_str(&sb, col_str(st, 3, ""));
      sb_append(&sb, ",\"position\":");
      sb_append_json_str(&sb, col_str(st, 4, ""));
      sb_append(&sb, ",\"bank_name\":");
      sb_append_json_str(&sb, col_str(st, 5, "ASSFB"));
      sb_append(&sb, ",\"created_at\":");
      sb_append_json_str(&sb, col_str(st, 6, ""));
      sb_append(&sb, "}");
    }
    sb_append(&sb, "]}");
    sqlite3_finalize(st);
    json_send(s, 200, sb.data);
    sb_free(&sb);
    return;
  }

  /* Admin: Add another administrator with full admin access */
  if (!strcmp(path, "/api/admin/create-admin") && !strcmp(method, "POST")) {
    char aid[60], pin[30], n[200], a[300], p[150], b[100];
    getstr(body, "admin_id", aid, sizeof(aid));
    getstr(body, "pin", pin, sizeof(pin));
    getstr(body, "name", n, sizeof(n));
    getstr(body, "address", a, sizeof(a));
    getstr(body, "position", p, sizeof(p));
    getstr(body, "bank_name", b, sizeof(b));
    trim_inplace(aid);
    trim_inplace(pin);
    trim_inplace(n);
    trim_inplace(a);
    trim_inplace(p);
    trim_inplace(b);

    if (!is_valid_id(aid, 2, 40) || !is_valid_pin(pin) || !n[0] || !a[0] || !p[0]) {
      json_error(s, 400, "Admin ID (2-40 chars, no spaces), 4-digit PIN, name, address and position are required");
      return;
    }

    if (!b[0]) {
      sqlite3_stmt *bst = NULL;
      if (sqlite3_prepare_v2(db, "SELECT bank_name FROM admin ORDER BY id LIMIT 1", -1, &bst, 0) == SQLITE_OK) {
        if (sqlite3_step(bst) == SQLITE_ROW) snprintf(b, sizeof(b), "%s", col_str(bst, 0, "ASSFB"));
      }
      sqlite3_finalize(bst);
      if (!b[0]) snprintf(b, sizeof(b), "ASSFB");
    }

    char ts[32];
    now_local(ts, sizeof(ts));
    sqlite3_stmt *st = NULL;
    sqlite3_prepare_v2(
        db,
        "INSERT INTO admin(admin_id,pin,name,address,position,bank_name,created_at) VALUES(?,?,?,?,?,?,?)",
        -1, &st, 0);
    sqlite3_bind_text(st, 1, aid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, pin, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, n, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, a, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, p, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, b, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 7, ts, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);

    if (rc == SQLITE_DONE) {
      StrBuf sb;
      sb_init(&sb, 384);
      sb_append(&sb, "{\"message\":");
      sb_append_json_str(&sb, "New administrator added with full admin access");
      sb_append(&sb, ",\"admin_id\":");
      sb_append_json_str(&sb, aid);
      sb_append(&sb, ",\"name\":");
      sb_append_json_str(&sb, n);
      sb_append(&sb, "}");
      json_send(s, 200, sb.data);
      sb_free(&sb);
    } else {
      json_error(s, 400, "Could not add administrator. Admin Login ID may already exist.");
    }
    return;
  }

  /* Admin: Edit customer profile details and/or reset PIN */
  if (!strcmp(path, "/api/admin/update-account") && !strcmp(method, "POST")) {
    char a[100], n[200], ad[300], ph[80], pin[30], em[180], dob[40], kind[60];
    getstr(body, "account", a, sizeof(a));
    getstr(body, "name", n, sizeof(n));
    getstr(body, "address", ad, sizeof(ad));
    getstr(body, "phone", ph, sizeof(ph));
    getstr(body, "pin", pin, sizeof(pin));
    getstr(body, "email", em, sizeof(em));
    getstr(body, "dob", dob, sizeof(dob));
    getstr(body, "account_type", kind, sizeof(kind));
    trim_inplace(a);
    trim_inplace(n);
    trim_inplace(ad);
    trim_inplace(ph);
    trim_inplace(pin);
    trim_inplace(em);
    trim_inplace(dob);
    trim_inplace(kind);
    if (!kind[0]) snprintf(kind, sizeof(kind), "Savings");

    if (!a[0] || !n[0] || !ad[0]) {
      json_error(s, 400, "Account number, name and address are required");
      return;
    }
    if (!is_valid_account_type(kind)) {
      json_error(s, 400, "Account type must be Savings, Current, or Student");
      return;
    }
    if (pin[0] && !is_valid_pin(pin)) {
      json_error(s, 400, "New customer PIN must be exactly 4 digits");
      return;
    }

    sqlite3_stmt *st = NULL;
    const char *q = pin[0]
        ? "UPDATE accounts SET name=?,address=?,phone=?,email=?,dob=?,account_type=?,pin=? WHERE account=?"
        : "UPDATE accounts SET name=?,address=?,phone=?,email=?,dob=?,account_type=? WHERE account=?";
    sqlite3_prepare_v2(db, q, -1, &st, 0);
    sqlite3_bind_text(st, 1, n, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, ad, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, ph, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, em, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 5, dob, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 6, kind, -1, SQLITE_TRANSIENT);
    if (pin[0]) {
      sqlite3_bind_text(st, 7, pin, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(st, 8, a, -1, SQLITE_TRANSIENT);
    } else {
      sqlite3_bind_text(st, 7, a, -1, SQLITE_TRANSIENT);
    }
    sqlite3_step(st);
    int changes = sqlite3_changes(db);
    sqlite3_finalize(st);
    if (changes) {
      json_send(s, 200, pin[0]
          ? "{\"message\":\"Customer details and PIN updated successfully\"}"
          : "{\"message\":\"All account holder details updated\"}");
    } else {
      json_error(s, 404, "Account not found");
    }
    return;
  }

  json_error(s, 404, "API route not found");
}

/* ---------- HTTP Request Reader (handles split header/body packets) ---------- */
static void handle_client(socket_t client) {
#ifdef _WIN32
  DWORD timeout_ms = 3000;
  setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout_ms, sizeof(timeout_ms));
#else
  struct timeval tv = {3, 0};
  setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif

  char *req = (char *)malloc(MAX_REQ);
  if (!req) {
    CLOSESOCK(client);
    return;
  }
  size_t total = 0;
  char *hdr_end = NULL;
  size_t content_len = 0;

  while (total < MAX_REQ - 1) {
    int n = recv(client, req + total, (int)(MAX_REQ - 1 - total), 0);
    if (n <= 0) break;
    total += (size_t)n;
    req[total] = '\0';

    if (!hdr_end) {
      hdr_end = strstr(req, "\r\n\r\n");
      if (hdr_end) {
        const char *p = req;
        while (p < hdr_end) {
          if (STRNCASECMP(p, "Content-Length:", 15) == 0) {
            content_len = (size_t)strtoul(p + 15, NULL, 10);
            break;
          }
          const char *nl = strstr(p, "\r\n");
          if (!nl || nl >= hdr_end) break;
          p = nl + 2;
        }
      }
    }
    if (hdr_end) {
      size_t body_have = total - (size_t)((hdr_end + 4) - req);
      if (body_have >= content_len) break;
    }
  }

  if (total == 0 || !hdr_end) {
    if (total > 0) json_error(client, 400, "Bad HTTP request");
    free(req);
    CLOSESOCK(client);
    return;
  }

  char method[16] = "", path[512] = "";
  sscanf(req, "%15s %511s", method, path);
  char *body = hdr_end + 4;
  if (content_len > 0 && (size_t)(total - (size_t)(body - req)) > content_len) {
    body[content_len] = '\0';
  }
  route(client, method, path, body);
  free(req);
  CLOSESOCK(client);
}

int main(int argc, char **argv) {
  init_base_dir(argc > 0 ? argv[0] : NULL);
  init_db();
  const char *render_port = getenv("PORT");
if (render_port && *render_port) {
    PORT = atoi(render_port);
}

#ifdef _WIN32
  WSADATA w;
  WSAStartup(MAKEWORD(2, 2), &w);
#endif

  int opt = 1;
  int v6only = 0;
  socket_t server = socket(AF_INET6, SOCK_STREAM, 0);
  int bound = 0;
  if (server != (socket_t)-1) {
#ifdef _WIN32
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
    setsockopt(server, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&v6only, sizeof(v6only));
#else
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(server, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only));
#endif
    struct sockaddr_in6 addr6;
    memset(&addr6, 0, sizeof(addr6));
    addr6.sin6_family = AF_INET6;
    addr6.sin6_addr = in6addr_any;
    addr6.sin6_port = htons(PORT);
    if (bind(server, (struct sockaddr *)&addr6, sizeof(addr6)) == 0) bound = 1;
    else {
      CLOSESOCK(server);
      server = (socket_t)-1;
    }
  }
  if (!bound) {
    server = socket(AF_INET, SOCK_STREAM, 0);
#ifdef _WIN32
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
#else
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(PORT);
    if (bind(server, (struct sockaddr *)&addr, sizeof(addr)) == 0) bound = 1;
  }
  if (!bound || listen(server, 32) < 0) {
    perror("Server start failed");
    return 1;
  }
  printf("ASSFB server running at http://localhost:%d\n", PORT);
  fflush(stdout);

  for (;;) {
    socket_t client = accept(server, NULL, NULL);
    if (client < 0) continue;
    handle_client(client);
  }
  return 0;
}
