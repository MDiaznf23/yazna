/* bus.c — D-Bus lewat libdbus, menumpang di event loop yang sama.
 * Hanya mengubah pesan <-> nilai Lua; layanannya (notifikasi, media, ...) ada di
 * runtime/. Koneksi baru dibuka saat pertama kali dipakai. */
#include "yazna.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static DBusConnection *con[2];              /* 0 session, 1 system */
static bool failed[2];

/* ---------- libdbus <-> epoll ---------- */
typedef struct { DBusWatch *w; Source *s; int fd; } Watch;

static void watch_ready(void *ud) {
    Watch *k = ud;
    dbus_watch_handle(k->w, dbus_watch_get_flags(k->w));
}
static void watch_toggle(DBusWatch *w, void *ud) {
    (void)ud;
    Watch *k = dbus_watch_get_data(w);
    bool on = dbus_watch_get_enabled(w);
    if (on && !k->s) {
        /* baca & tulis memakai fd yang sama, epoll butuh dua fd berbeda */
        bool out = dbus_watch_get_flags(w) & DBUS_WATCH_WRITABLE;
        k->fd = dup(dbus_watch_get_unix_fd(w));
        k->s = out ? src_add_out(k->fd, watch_ready, k) : src_add(k->fd, watch_ready, k);
    } else if (!on && k->s) { src_del(k->s); close(k->fd); k->s = NULL; }
}
static dbus_bool_t watch_add(DBusWatch *w, void *ud) {
    Watch *k = calloc(1, sizeof *k);
    k->w = w;
    dbus_watch_set_data(w, k, NULL);
    watch_toggle(w, ud);
    return TRUE;
}
static void watch_del(DBusWatch *w, void *ud) {
    (void)ud;
    Watch *k = dbus_watch_get_data(w);
    if (!k) return;
    if (k->s) { src_del(k->s); close(k->fd); }
    dbus_watch_set_data(w, NULL, NULL);
    free(k);
}
static void to_fire(Timer *t) { dbus_timeout_handle(t->ud); }
static void to_toggle(DBusTimeout *t, void *ud) {
    (void)ud;
    Timer *k = dbus_timeout_get_data(t);
    timer_del(k);
    dbus_timeout_set_data(t, dbus_timeout_get_enabled(t) ?
        timer_add(dbus_timeout_get_interval(t), true, false, to_fire, t) : NULL, NULL);
}
static dbus_bool_t to_add(DBusTimeout *t, void *ud) { to_toggle(t, ud); return TRUE; }
static void to_del(DBusTimeout *t, void *ud) {
    (void)ud;
    timer_del(dbus_timeout_get_data(t));
    dbus_timeout_set_data(t, NULL, NULL);
}

static DBusHandlerResult on_message(DBusConnection *c, DBusMessage *m, void *ud);

static DBusConnection *get(int which) {
    if (con[which]) return con[which];
    if (failed[which]) return NULL;
    DBusError e;
    dbus_error_init(&e);
    DBusConnection *c = dbus_bus_get_private(which ? DBUS_BUS_SYSTEM : DBUS_BUS_SESSION, &e);
    if (!c) {
        fprintf(stderr, "yazna: D-Bus %s tidak tersedia: %s\n", which ? "system" : "session", e.message ? e.message : "?");
        dbus_error_free(&e);
        failed[which] = true;               /* jangan dicoba terus-menerus */
        return NULL;
    }
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    dbus_connection_set_watch_functions(c, watch_add, watch_del, watch_toggle, NULL, NULL);
    dbus_connection_set_timeout_functions(c, to_add, to_del, to_toggle, NULL, NULL);
    dbus_connection_add_filter(c, on_message, (void *)(intptr_t)which, NULL);
    return con[which] = c;
}

void bus_pump(void) {
    for (int i = 0; i < 2; i++) {
        if (!con[i]) continue;
        while (dbus_connection_dispatch(con[i]) == DBUS_DISPATCH_DATA_REMAINS) {}
        if (!dbus_connection_get_is_connected(con[i])) {
            fprintf(stderr, "yazna: D-Bus %s terputus\n", i ? "system" : "session");
            dbus_connection_unref(con[i]);
            con[i] = NULL; failed[i] = true;
        }
    }
}
void bus_retry(void) { failed[0] = failed[1] = false; }

/* ---------- pesan -> Lua ---------- */
static void push_iter(lua_State *L, DBusMessageIter *it) {
    luaL_checkstack(L, 6, "D-Bus: terlalu dalam");
    DBusMessageIter sub;
    DBusBasicValue v;
    int t = dbus_message_iter_get_arg_type(it);
    switch (t) {
    case DBUS_TYPE_VARIANT:                 /* variant dibuka: Lua sudah bertipe dinamis */
        dbus_message_iter_recurse(it, &sub);
        push_iter(L, &sub);
        return;
    case DBUS_TYPE_ARRAY: {
        int et = dbus_message_iter_get_element_type(it);
        dbus_message_iter_recurse(it, &sub);
        if (et == DBUS_TYPE_BYTE) {
            const char *d = NULL; int n = 0;
            if (dbus_message_iter_get_arg_type(&sub)) dbus_message_iter_get_fixed_array(&sub, &d, &n);
            lua_pushlstring(L, d ? d : "", n);
            return;
        }
        lua_newtable(L);
        for (int i = 1; dbus_message_iter_get_arg_type(&sub); i++, dbus_message_iter_next(&sub)) {
            if (et == DBUS_TYPE_DICT_ENTRY) {
                DBusMessageIter kv;
                dbus_message_iter_recurse(&sub, &kv);
                push_iter(L, &kv);
                dbus_message_iter_next(&kv);
                push_iter(L, &kv);
                if (lua_isnil(L, -2)) lua_pop(L, 2); else lua_rawset(L, -3);
            } else { push_iter(L, &sub); lua_rawseti(L, -2, i); }
        }
        return; }
    case DBUS_TYPE_STRUCT:
        dbus_message_iter_recurse(it, &sub);
        lua_newtable(L);
        for (int i = 1; dbus_message_iter_get_arg_type(&sub); i++, dbus_message_iter_next(&sub)) {
            push_iter(L, &sub);
            lua_rawseti(L, -2, i);
        }
        return;
    case DBUS_TYPE_INVALID: case DBUS_TYPE_UNIX_FD: lua_pushnil(L); return;
    }
    dbus_message_iter_get_basic(it, &v);
    switch (t) {
    case DBUS_TYPE_BYTE: lua_pushnumber(L, v.byt); break;
    case DBUS_TYPE_BOOLEAN: lua_pushboolean(L, v.bool_val); break;
    case DBUS_TYPE_INT16: lua_pushnumber(L, v.i16); break;
    case DBUS_TYPE_UINT16: lua_pushnumber(L, v.u16); break;
    case DBUS_TYPE_INT32: lua_pushnumber(L, v.i32); break;
    case DBUS_TYPE_UINT32: lua_pushnumber(L, v.u32); break;
    case DBUS_TYPE_INT64: lua_pushnumber(L, (double)v.i64); break;
    case DBUS_TYPE_UINT64: lua_pushnumber(L, (double)v.u64); break;
    case DBUS_TYPE_DOUBLE: lua_pushnumber(L, v.dbl); break;
    default: lua_pushstring(L, v.str);
    }
}
static int push_args(lua_State *L, DBusMessage *m) {
    DBusMessageIter it;
    int n = 0;
    if (!dbus_message_iter_init(m, &it)) return 0;
    do { push_iter(L, &it); n++; } while (dbus_message_iter_next(&it));
    return n;
}

/* ---------- Lua -> pesan ----------
 * libdbus memanggil abort() bila diberi nilai yang tidak sah, jadi semuanya
 * diperiksa dulu di sini. NULL = sukses, selain itu pesan error. */
static const char *append(lua_State *L, DBusMessageIter *it, DBusSignatureIter *sg, int i) {
    if (!lua_checkstack(L, 8)) return "terlalu dalam";
    if (i < 0) i = lua_gettop(L) + i + 1;
    int t = dbus_signature_iter_get_current_type(sg);
    DBusSignatureIter in;
    DBusMessageIter sub;
    const char *err = NULL;
    if (t == DBUS_TYPE_VARIANT) {           /* ditulis sebagai { "s", nilai } */
        if (!lua_istable(L, i)) return "variant harus { \"tanda\", nilai }";
        lua_rawgeti(L, i, 1);
        lua_rawgeti(L, i, 2);
        const char *vs = lua_tostring(L, -2);
        if (!vs || !dbus_signature_validate_single(vs, NULL)) { lua_pop(L, 2); return "tanda variant tidak sah"; }
        dbus_signature_iter_init(&in, vs);
        dbus_message_iter_open_container(it, t, vs, &sub);
        err = append(L, &sub, &in, -1);
        lua_pop(L, 2);
        dbus_message_iter_close_container(it, &sub);
        return err;
    }
    if (t == DBUS_TYPE_ARRAY) {
        dbus_signature_iter_recurse(sg, &in);
        char *es = dbus_signature_iter_get_signature(&in);
        int et = dbus_signature_iter_get_current_type(&in);
        dbus_message_iter_open_container(it, t, es, &sub);
        dbus_free(es);
        if (!lua_istable(L, i)) err = "array harus tabel";
        else if (et == DBUS_TYPE_DICT_ENTRY) {
            lua_pushnil(L);
            while (!err && lua_next(L, i)) {
                DBusSignatureIter kv;
                DBusMessageIter e;
                dbus_signature_iter_recurse(&in, &kv);
                dbus_message_iter_open_container(&sub, DBUS_TYPE_DICT_ENTRY, NULL, &e);
                lua_pushvalue(L, -2);       /* salinan: tostring tidak boleh mengubah kunci lua_next */
                err = append(L, &e, &kv, -1);
                lua_pop(L, 1);
                dbus_signature_iter_next(&kv);
                if (!err) err = append(L, &e, &kv, -1);
                if (err) dbus_message_iter_abandon_container(&sub, &e);
                else dbus_message_iter_close_container(&sub, &e);
                lua_pop(L, 1);
            }
            if (err) lua_pop(L, 1);         /* kunci yang tertinggal */
        } else for (int k = 1, n = lua_objlen(L, i); k <= n && !err; k++) {
            lua_rawgeti(L, i, k);
            err = append(L, &sub, &in, -1);
            lua_pop(L, 1);
        }
        if (err) dbus_message_iter_abandon_container(it, &sub); else dbus_message_iter_close_container(it, &sub);
        return err;
    }
    if (t == DBUS_TYPE_STRUCT) {
        if (!lua_istable(L, i)) return "struct harus tabel";
        dbus_signature_iter_recurse(sg, &in);
        dbus_message_iter_open_container(it, t, NULL, &sub);
        int k = 1;
        do {
            lua_rawgeti(L, i, k++);
            err = append(L, &sub, &in, -1);
            lua_pop(L, 1);
        } while (!err && dbus_signature_iter_next(&in));
        if (err) dbus_message_iter_abandon_container(it, &sub); else dbus_message_iter_close_container(it, &sub);
        return err;
    }
    DBusBasicValue v;
    memset(&v, 0, sizeof v);
    if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH || t == DBUS_TYPE_SIGNATURE) {
        if (!lua_isstring(L, i)) return "harus string";
        v.str = (char *)lua_tostring(L, i);
        if (strlen(v.str) != lua_objlen(L, i) || !dbus_validate_utf8(v.str, NULL)) return "string bukan UTF-8";
        if (t == DBUS_TYPE_OBJECT_PATH && !dbus_validate_path(v.str, NULL)) return "path objek tidak sah";
        if (t == DBUS_TYPE_SIGNATURE && !dbus_signature_validate(v.str, NULL)) return "tanda tidak sah";
    } else if (t == DBUS_TYPE_BOOLEAN) v.bool_val = lua_toboolean(L, i);
    else {
        if (!lua_isnumber(L, i)) return "harus angka";
        double d = lua_tonumber(L, i);
        switch (t) {
        case DBUS_TYPE_BYTE: v.byt = (int)d; break;
        case DBUS_TYPE_INT16: v.i16 = (int)d; break;
        case DBUS_TYPE_UINT16: v.u16 = (int)d; break;
        case DBUS_TYPE_INT32: v.i32 = (int64_t)d; break;
        case DBUS_TYPE_UINT32: v.u32 = (int64_t)d; break;
        case DBUS_TYPE_INT64: v.i64 = (int64_t)d; break;
        case DBUS_TYPE_UINT64: v.u64 = d < 0 ? 0 : (uint64_t)d; break;
        case DBUS_TYPE_DOUBLE: v.dbl = d; break;
        default: return "tipe tidak didukung";
        }
    }
    dbus_message_iter_append_basic(it, t, &v);
    return NULL;
}

/* tabel argumen di indeks `i`; nilai ke-k untuk tanda ke-k */
static const char *append_args(lua_State *L, DBusMessage *m, const char *sig, int i) {
    if (!sig || !*sig) return NULL;
    if (!dbus_signature_validate(sig, NULL)) return "tanda argumen tidak sah";
    if (!lua_istable(L, i)) return "args harus tabel";
    DBusSignatureIter sg;
    DBusMessageIter it;
    dbus_signature_iter_init(&sg, sig);
    dbus_message_iter_init_append(m, &it);
    int k = 1, top = lua_gettop(L);
    const char *err;
    do {
        lua_rawgeti(L, i, k++);
        err = append(L, &it, &sg, -1);
        lua_settop(L, top);
    } while (!err && dbus_signature_iter_next(&sg));
    return err;
}

/* ---------- panggilan keluar ---------- */
typedef struct Call Call;
struct Call { Call *next; Gen *gen; int ref; };
static Call *calls;

static void call_free(void *p) {
    Call *c = p;
    for (Call **q = &calls; *q; q = &(*q)->next) if (*q == c) { *q = c->next; break; }
    if (c->gen) luaL_unref(c->gen->L, LUA_REGISTRYINDEX, c->ref);
    free(c);
}
static void call_done(DBusPendingCall *p, void *ud) {
    Call *c = ud;
    DBusMessage *m = dbus_pending_call_steal_reply(p);
    if (c->gen && m) {
        lua_State *L = c->gen->L;
        bool ok = dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_RETURN;
        lua_pushboolean(L, ok);
        lua_callref(c->gen, c->ref, 1 + push_args(L, m));
    }
    if (m) dbus_message_unref(m);
    dbus_pending_call_unref(p);
}

static int which_arg(lua_State *L, int i) { return !strcmp(luaL_checkstring(L, i), "system"); }

/* (bus, tujuan, path, iface, metode, tanda, args, fn|nil) -> terkirim? */
int bus_call(lua_State *L) {
    Gen *g = lua_touserdata(L, lua_upvalueindex(1));
    int w = which_arg(L, 1);
    const char *d = luaL_checkstring(L, 2), *p = luaL_checkstring(L, 3), *i = luaL_checkstring(L, 4), *me = luaL_checkstring(L, 5);
    if (!dbus_validate_bus_name(d, NULL) || !dbus_validate_path(p, NULL) || !dbus_validate_interface(i, NULL) || !dbus_validate_member(me, NULL))
        return luaL_error(L, "D-Bus: nama tujuan/path/interface/metode tidak sah");
    DBusConnection *c = get(w);
    if (!c) { lua_pushboolean(L, 0); return 1; }
    DBusMessage *m = dbus_message_new_method_call(d, p, i, me);
    const char *err = append_args(L, m, luaL_optstring(L, 6, ""), 7);
    if (err) { dbus_message_unref(m); return luaL_error(L, "D-Bus %s: %s", me, err); }
    if (lua_isfunction(L, 8)) {
        DBusPendingCall *pc = NULL;
        dbus_connection_send_with_reply(c, m, &pc, 10000);
        if (pc) {
            Call *k = calloc(1, sizeof *k);
            k->gen = g; k->next = calls; calls = k;
            lua_pushvalue(L, 8);
            k->ref = luaL_ref(L, LUA_REGISTRYINDEX);
            dbus_pending_call_set_notify(pc, call_done, k, call_free);
        }
    } else {
        dbus_message_set_no_reply(m, TRUE);
        dbus_connection_send(c, m, NULL);
    }
    dbus_message_unref(m);
    lua_pushboolean(L, 1);
    return 1;
}

/* (bus, path, iface, sinyal, tanda, args) */
int bus_emit(lua_State *L) {
    DBusConnection *c = get(which_arg(L, 1));
    const char *p = luaL_checkstring(L, 2), *i = luaL_checkstring(L, 3), *me = luaL_checkstring(L, 4);
    if (!dbus_validate_path(p, NULL) || !dbus_validate_interface(i, NULL) || !dbus_validate_member(me, NULL))
        return luaL_error(L, "D-Bus: path/interface/sinyal tidak sah");
    if (!c) return 0;
    DBusMessage *m = dbus_message_new_signal(p, i, me);
    const char *err = append_args(L, m, luaL_optstring(L, 5, ""), 6);
    if (!err) dbus_connection_send(c, m, NULL);
    dbus_message_unref(m);
    return err ? luaL_error(L, "D-Bus %s: %s", me, err) : 0;
}

/* ---------- match & nama, dimiliki per generasi config ---------- */
typedef struct Own Own;
struct Own { Own *next; Gen *gen; int bus; bool name; char *s; };
static Own *owns;

static bool own_has(int bus, bool name, const char *s) {
    for (Own *o = owns; o; o = o->next) if (o->bus == bus && o->name == name && !strcmp(o->s, s)) return true;
    return false;
}
static void own_add(Gen *g, int bus, bool name, const char *s) {
    Own *o = calloc(1, sizeof *o);
    *o = (Own){ owns, g, bus, name, strdup(s) };
    owns = o;
}
int bus_match(lua_State *L) {               /* (bus, aturan) */
    int w = which_arg(L, 1);
    const char *r = luaL_checkstring(L, 2);
    DBusConnection *c = get(w);
    if (!c) return 0;
    if (!own_has(w, false, r)) dbus_bus_add_match(c, r, NULL);
    own_add(lua_touserdata(L, lua_upvalueindex(1)), w, false, r);
    return 0;
}
int bus_name(lua_State *L) {                /* (bus, nama) -> berhasil? */
    int w = which_arg(L, 1);
    const char *s = luaL_checkstring(L, 2);
    if (!dbus_validate_bus_name(s, NULL)) return luaL_error(L, "D-Bus: nama tidak sah");
    DBusConnection *c = get(w);
    bool ok = c && (own_has(w, true, s) ||
        dbus_bus_request_name(c, s, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER);
    if (ok) own_add(lua_touserdata(L, lua_upvalueindex(1)), w, true, s);
    lua_pushboolean(L, ok);
    return 1;
}
void bus_drop_gen(Gen *g) {
    for (Call *c = calls; c; c = c->next) if (c->gen == g) c->gen = NULL;
    for (Own **q = &owns; *q;) {
        Own *o = *q;
        if (o->gen != g) { q = &o->next; continue; }
        *q = o->next;
        if (con[o->bus] && !own_has(o->bus, o->name, o->s)) {
            if (o->name) dbus_bus_release_name(con[o->bus], o->s, NULL);
            else dbus_bus_remove_match(con[o->bus], o->s, NULL);
        }
        free(o->s); free(o);
    }
}

/* ---------- pesan masuk: hook(bus, jenis, pengirim, path, iface, nama, ...) ---------- */
static DBusHandlerResult on_message(DBusConnection *c, DBusMessage *m, void *ud) {
    int t = dbus_message_get_type(m), w = (intptr_t)ud;
    if ((t != DBUS_MESSAGE_TYPE_SIGNAL && t != DBUS_MESSAGE_TYPE_METHOD_CALL) || !g_gen || g_gen->ref_bus == LUA_NOREF)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    lua_State *L = g_gen->L;
    int top = lua_gettop(L);
    bool call = t == DBUS_MESSAGE_TYPE_METHOD_CALL;
    lua_rawgeti(L, LUA_REGISTRYINDEX, g_gen->ref_bus);
    lua_pushstring(L, w ? "system" : "session");
    lua_pushstring(L, call ? "call" : "signal");
    lua_pushstring(L, dbus_message_get_sender(m));
    lua_pushstring(L, dbus_message_get_path(m));
    lua_pushstring(L, dbus_message_get_interface(m));
    lua_pushstring(L, dbus_message_get_member(m));
    int n = push_args(L, m);
    bool ok = lua_docall(g_gen, 6 + n, 2);  /* panggilan: kembali (tanda, args) */
    DBusHandlerResult res = DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (call && (!ok || lua_isstring(L, -2))) {
        res = DBUS_HANDLER_RESULT_HANDLED;
        if (!dbus_message_get_no_reply(m)) {
            DBusMessage *r = ok ? dbus_message_new_method_return(m) : NULL;
            const char *err = ok ? append_args(L, r, lua_tostring(L, -2), lua_gettop(L)) : "error di config (lihat log yazna)";
            if (err) { if (r) dbus_message_unref(r); r = dbus_message_new_error(m, DBUS_ERROR_FAILED, err); }
            dbus_connection_send(c, r, NULL);
            dbus_message_unref(r);
        }
    }
    lua_settop(L, top);
    return res;
}

void bus_close(void) {
    for (int i = 0; i < 2; i++)
        if (con[i]) {
            dbus_connection_flush(con[i]);
            dbus_connection_close(con[i]);
            dbus_connection_unref(con[i]);
            con[i] = NULL;
        }
}
