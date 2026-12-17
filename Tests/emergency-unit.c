#define _GNU_SOURCE
#include "../emergency/locker.h"
#include "test-check.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static int submissions, errors;
int64_t monotonic_ms(void) { return 1000; }
void lock_log(const char *reason) { (void)reason; }
void locker_error(struct locker *app,const char *reason) { (void)app;(void)reason; ++errors; }
void locker_changed(struct locker *app) { (void)app; }
void locker_submit(struct locker *app) { ++submissions; input_reset_all(app); }
void locker_cancel(struct locker *app) { secret_clear(app->secret); input_reset_all(app); }

static void layout(struct seat *s,const char *name,const char *options) {
    xkb_state_unref(s->state); xkb_keymap_unref(s->keymap);
    struct xkb_rule_names names={.layout=name,.options=options};
    s->keymap=xkb_keymap_new_from_names(s->app->xkb,&names,0); CHECK(s->keymap);
    s->state=xkb_state_new(s->keymap); CHECK(s->state);
    xkb_compose_state_reset(s->compose); secret_clear(s->app->secret);
}
static void response_boundaries(void) {
    struct secret secret={0};
    const char *scalars[]={"x", "\xc3\xa9", "\xe4\xb8\xad", "\xf0\x9f\x98\x80"};
    for (size_t width=1;width<=4;++width) {
        secret_clear(&secret);
        for (size_t i=0;i<(AERIAL_AUTH_MAX_RESP_SIZE-1)/width;++i)
            CHECK(secret_append(&secret,scalars[width-1],width,false));
        while (secret.length<AERIAL_AUTH_MAX_RESP_SIZE-1)
            CHECK(secret_append(&secret,"x",1,false));
        CHECK(!secret_append(&secret,scalars[width-1],width,false));
        CHECK(secret.length==AERIAL_AUTH_MAX_RESP_SIZE-1 && secret.draft[secret.length]==0);
        secret_backspace(&secret);
        CHECK(secret_append(&secret,"x",1,false) == (AERIAL_AUTH_MAX_RESP_SIZE > 1));
    }
    secret_clear(&secret);
}

static void draft_editing(void) {
    struct secret secret={0};
    const size_t limit = AERIAL_AUTH_MAX_RESP_SIZE - 1;
    const char *mixed = "a\xc3\xa9\xf0\x9f\x98\x80";
    const size_t widths[] = {0, 1, 3, 7};
    size_t count = 0;
    while (count < 3 && widths[count + 1] <= limit) ++count;
    CHECK(secret_append(&secret, mixed, widths[count], false));
    CHECK(secret.scalars == count && secret.length == widths[count]);
    for (;;) {
        secret_backspace(&secret);
        if (count) --count;
        CHECK(secret.length == widths[count] && secret.scalars == count);
        for (size_t i = secret.length; i < sizeof(secret.draft); ++i) CHECK(!secret.draft[i]);
        if (!count) break;
    }
    const char *bad[]={"\0","\xc0\x80","\xed\xa0\x80","\xf4\x90\x80\x80","\xe2\x82"};
    size_t sizes[]={1,2,3,4,2};
    for (unsigned i=0;i<5;++i) CHECK(!secret_append(&secret,bad[i],sizes[i],false));
    for (size_t i=0;i<limit;++i) CHECK(secret_append(&secret,"x",1,false));
    CHECK(!secret_append(&secret,"a",1,false)); CHECK(secret.length==limit);
    secret_clear(&secret);
    CHECK(secret_append(&secret,"   ",3,true)); CHECK(secret.length==0 && secret.scalars==0);
    const size_t trimmed = limit < 3 ? limit : 3;
    CHECK(secret_append(&secret,"  a b",2 + trimmed,true));
    const bool add_space = limit > trimmed;
    if (add_space) CHECK(secret_append(&secret," ",1,true));
    CHECK(secret.length==trimmed + add_space && secret.scalars==secret.length
          && !memcmp(secret.draft,"a b ",secret.length));
    secret_clear(&secret);
    const size_t leading = limit < 5 ? limit : 5;
    CHECK(secret_append(&secret,"  a b",leading,false));
    CHECK(secret.length==leading && !memcmp(secret.draft,"  a b",leading));
    secret_clear(&secret);
    for (size_t i=0;i<sizeof(secret);++i) CHECK(!((unsigned char *)&secret)[i]);
}

static void scalar_key(struct seat *seat, uint32_t key, const char *scalar) {
    struct secret *secret = seat->app->secret;
    const size_t before = secret->length, length = strlen(scalar);
    const bool fits = length <= AERIAL_AUTH_MAX_RESP_SIZE - 1 - before;
    const int before_errors = errors;
    input_key(seat, key, false);
    // xkbcommon can write only a terminator into a one-byte buffer; the
    // keyboard handler sees no printable input in that case.
    CHECK(errors == before_errors + (!fits && AERIAL_AUTH_MAX_RESP_SIZE > 1));
    CHECK(secret->length == before + (fits ? length : 0));
    if (fits) CHECK(!memcmp(secret->draft + before, scalar, length));
    for (size_t i=0;i<sizeof(secret->scratch);++i) CHECK(!secret->scratch[i]);
}

int main(void) {
    response_boundaries();
    draft_editing();
    struct secret secret={0};
    struct locker app={.secret=&secret,.locked=true};
    app.xkb=xkb_context_new(0); CHECK(app.xkb);
    app.compose_table=xkb_compose_table_new_from_locale(app.xkb,"C.UTF-8",0); CHECK(app.compose_table);
    struct seat seat={.app=&app,.focused=true,.rate=25,.delay=400}; app.seats=&seat;
    seat.compose=xkb_compose_state_new(app.compose_table,0); CHECK(seat.compose);
    layout(&seat,"us","compose:ralt");
    scalar_key(&seat,30,"a");
    xkb_state_update_mask(seat.state,1,0,0,0,0,0);
    scalar_key(&seat,30,"A");
    xkb_state_update_mask(seat.state,0,0,2,0,0,0);
    scalar_key(&seat,30,"A");
    xkb_state_update_mask(seat.state,4,0,0,0,0,0);
    input_key(&seat,22,false); CHECK(!secret.length); /* Ctrl-U */
    xkb_state_update_mask(seat.state,0,0,0,0,0,0);
    input_key(&seat,100,false); input_key(&seat,40,false);
    scalar_key(&seat,18,"\xc3\xa9"); /* Compose ' e */
    CHECK(secret.scalars == (AERIAL_AUTH_MAX_RESP_SIZE >= 3));
    input_key(&seat,14,false); CHECK(!secret.length);
    input_key(&seat,28,false); input_key(&seat,28,true); CHECK(submissions==1 && !seat.repeat_at);
    const int before_inactive = errors;
    app.busy=true; input_key(&seat,30,false); CHECK(!secret.length);
    app.busy=false; app.locked=false; input_key(&seat,30,false); CHECK(!secret.length); app.locked=true;
    seat.focused=false; input_key(&seat,30,false); CHECK(!secret.length); seat.focused=true;
    CHECK(errors == before_inactive);
    layout(&seat,"de",NULL);
    scalar_key(&seat,21,"z");
    xkb_mod_index_t altgr=xkb_keymap_mod_get_index(seat.keymap,"Mod5"); CHECK(altgr<32);
    xkb_state_update_mask(seat.state,1u<<altgr,0,0,0,0,0);
    scalar_key(&seat,16,"@");
    input_reset_all(&app); CHECK(!seat.repeat_at);
    if (AERIAL_AUTH_MAX_RESP_SIZE >= 4) CHECK(!errors);
    xkb_compose_state_unref(seat.compose); xkb_state_unref(seat.state); xkb_keymap_unref(seat.keymap);
    xkb_compose_table_unref(app.compose_table); xkb_context_unref(app.xkb);

    int w,h; size_t bytes;
    CHECK(!emergency_dimensions(0,1,1,&w,&h,&bytes));
    CHECK(!emergency_dimensions(UINT32_MAX,UINT32_MAX,2,&w,&h,&bytes));
    CHECK(!emergency_dimensions(1,1,0,&w,&h,&bytes));
    CHECK(emergency_dimensions(800,600,2,&w,&h,&bytes) && w==1600 && h==1200 && bytes==7680000);
    for (int scale=1;scale<=3;++scale) for (int rtl=0;rtl<=1;++rtl) {
        w=800*scale; h=600*scale;
        uint32_t *pixels=malloc((size_t)w*(size_t)h*4); CHECK(pixels);
        struct picture p={.rtl=rtl,.dots=AERIAL_AUTH_MAX_RESP_SIZE};
        emergency_draw(pixels,w,h,scale,&p);
        struct box b=emergency_box(w,h,scale,rtl);
        CHECK(b.x*2+b.width==w && b.y*2+b.height==h);
        CHECK(b.slot_size==b.height);
        CHECK((rtl?b.slot_x:b.slot_x+b.slot_size)==(rtl?b.x:b.x+b.width));
        CHECK(pixels[0]==0xff000000 && pixels[(size_t)b.y*w+b.x]==0xffffffff);
        p.error=true; emergency_draw(pixels,w,h,scale,&p);
        CHECK(pixels[(size_t)b.y*w+b.x]==0xffff6666);
        for (size_t i=0;i<(size_t)w*(size_t)h;++i)
            CHECK(pixels[i]==0xff000000 || pixels[i]==0xffffffff || pixels[i]==0xffff6666 || pixels[i]==0xff242424);
        free(pixels);
    }
    puts("EMERGENCY_UNIT_PASS utf8 limits wipe layouts shift caps altgr compose repeat focus geometry pixels");
    return 0;
}
