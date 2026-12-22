/* Shared by native.c and battle.c: the natives' argument list, guest memory access, guest stack
 * frames, each native's original address, and battle.c's hooks. */
#pragma once
#include <string.h>
#include "native.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#define MKDD_MTX_NEON 1 /* matrix natives on NEON single lanes (the PC stays on the verified double path) */
#endif

#define ARGS uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7
#define UNUSED_ARGS (void)a0, (void)a1, (void)a2, (void)a3, (void)a4, (void)a5, (void)a6, (void)a7
/* ---- guest memory access through M (MEM1 fast path, MMIO / locked cache otherwise) ---- */
ALWAYS_INLINE float ldf(Ctx *c, uint8_t *M, uint32_t a) {
    uint32_t u = (uint32_t)mld(c, M, a, 4);
    float f;
    memcpy(&f, &u, 4);
    return f;
}
ALWAYS_INLINE void stf(Ctx *c, uint8_t *M, uint32_t a, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    mst(c, M, a, 4, u);
}
ALWAYS_INLINE void ldfn(Ctx *c, uint8_t *M, uint32_t a, float *v, int n) {
    if (LIKELY(IS_RAM(a) && IS_RAM(a + 4u * n - 1))) {
        const uint8_t *p = M + (a & RAM_MASK);
        int i = 0;
#ifdef MKDD_MTX_NEON
        for (; i + 4 <= n; i += 4) vst1q_u8((uint8_t *)&v[i], vrev32q_u8(vld1q_u8(p + 4 * i)));
#endif
        for (; i < n; i++) { uint32_t u = (uint32_t)get_be(p + 4 * i, 4); memcpy(&v[i], &u, 4); }
    } else {
        for (int i = 0; i < n; i++) v[i] = ldf(c, M, a + 4 * i);
    }
}
ALWAYS_INLINE void stfn(Ctx *c, uint8_t *M, uint32_t a, const float *v, int n) {
    if (LIKELY(IS_RAM(a) && IS_RAM(a + 4u * n - 1))) {
        uint8_t *p = M + (a & RAM_MASK);
        int i = 0;
#ifdef MKDD_MTX_NEON
        for (; i + 4 <= n; i += 4) vst1q_u8(p + 4 * i, vrev32q_u8(vld1q_u8((const uint8_t *)&v[i])));
#endif
        for (; i < n; i++) { uint32_t u; memcpy(&u, &v[i], 4); put_be(p + 4 * i, 4, u); }
    } else {
        for (int i = 0; i < n; i++) stf(c, M, a + 4 * i, v[i]);
    }
}
ALWAYS_INLINE uint32_t ld32(Ctx *c, uint8_t *M, uint32_t a) { return (uint32_t)mld(c, M, a, 4); }
ALWAYS_INLINE uint32_t ld16(Ctx *c, uint8_t *M, uint32_t a) { return (uint32_t)mld(c, M, a, 2); }
/* A stack frame like the original's, for natives that call guest code (callees save LR in it). */
ALWAYS_INLINE uint32_t frame_push(Ctx *c, uint8_t *M, uint32_t size) {
    uint32_t old_sp = ctx_gpr(c, 1), sp = old_sp - size;
    mst(c, M, sp, 4, old_sp);
    ctx_set_gpr(c, 1, sp);
    return old_sp;
}
ALWAYS_INLINE void frame_pop(Ctx *c, uint32_t old_sp) { ctx_set_gpr(c, 1, old_sp); }
/* a guest string, "" none */
static inline void guest_str(Ctx *c, uint8_t *M, uint32_t a, char *out, size_t n) {
    size_t k = 0;
    for (; IS_RAM(a) && k < n - 1 && (out[k] = (char)mld(c, M, a + k, 1)); k++) {}
    out[k] = 0;
}
#define CP_DRIVER_NAMES 0x803512C0u /* DriverLoader::mscpaDriverName: char *[20] */

/* a guest pointer to RAM, not null */
ALWAYS_INLINE bool ram_ptr(uint32_t a) { return a && IS_RAM(a); }

/* each native's guest address (NAT_*), from the function names at start-up */
extern uint32_t g_native_addr[NATIVE_COUNT];

/* native.c's helpers for trick.c: a 3-vector made unit length; DriverModel d's top joint in its
 * base's frame (up, forward, joint, joints, base scale; false unreadable), HEAD_UP above the kart's
 * centre until one is seen; first-person cameras in this kart turned by r (rows + translation) */
void v3_norm(float v[3]);
bool driver_top(Ctx *c, uint8_t *M, uint32_t d, float out[5]);
#define HEAD_UP 145.0f
void fp_cams_turn(Ctx *c, uint8_t *M, uint32_t body, const float r[12]);
/* battle.c: once a frame, from the race camera (FUN_802b6bd4) */
void bai_tick(Ctx *c, uint8_t *M);
/* items.c: custom items */
uint64_t i_createModel__10ItemObjMgrFP12JKRSolidHeapUl(Ctx *c, uint8_t *M, ARGS);
uint64_t i_SlotItem__14ItemShuffleMgrFiUc(Ctx *c, uint8_t *M, ARGS);
uint64_t i_equipItemToKart__10ItemObjMgrFiiUcbUc(Ctx *c, uint8_t *M, ARGS);
uint64_t i_resetObject__7ItemObjFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_setStateDisappear__7ItemObjFb(Ctx *c, uint8_t *M, ARGS);
uint64_t i_chkColWallDisappear__11ItemGTurtleFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_setStateRelease__7ItemObjFb(Ctx *c, uint8_t *M, ARGS);
uint64_t i_MakeMashDash__8KartGameFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_IsHitKart__7ItemObjFiRCQ29JGeometry8TVec3_f_f(Ctx *c, uint8_t *M, ARGS);
uint64_t i_IsHitKart__8ItemBombFiRCQ29JGeometry8TVec3_f_f(Ctx *c, uint8_t *M, ARGS);
uint64_t i_simpleDraw__7ItemObjFUlPA4_fUl(Ctx *c, uint8_t *M, ARGS);
uint64_t i_drawSimpleModel__10ItemObjMgrFUlQ210ItemObjMgr23eDrawSimplModelItemTypeiP8LightObj(Ctx *c, uint8_t *M, ARGS);
uint64_t i_setLayoutData__6Race2DFv(Ctx *c, uint8_t *M, ARGS);
/* trick.c: Trick Style's battle (bai_tick's time up, battle.c's TRICKS row and the mode page) */
void trick_battle_tick(Ctx *c, uint8_t *M, uint32_t rm, int karts);
void trick_comp_set(Ctx *c, uint8_t *M, bool on);
void trick_type_skip(Ctx *c, uint8_t *M, uint32_t m);
/* lanpause.c's natives */
uint64_t i_tstPause__12PauseManagerFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_getPauseChoice__12PauseManagerFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i___ct__7Pause2DFP7JKRHeap(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_80115040(Ctx *c, uint8_t *M, ARGS);
/* battle.c's natives */
uint64_t i_FUN_8018c878(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_8018712c(Ctx *c, uint8_t *M, ARGS);
uint64_t i_changeText__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_setVSMGRank__6Goal2DFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_loadCrsData__6CourseFb(Ctx *c, uint8_t *M, ARGS);
uint64_t i___ct__7GameAppFUlPCcPv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_802b1f60(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_802b2174(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_802be4cc(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_802be8d4(Ctx *c, uint8_t *M, ARGS);
/* customtrack.c's: every race's course load (custom tracks, SINGLE COURSE, custom cups) */
uint64_t i_loadCourseData__6ResMgrF9ECourseIDQ26ResMgr11CourseOrder(Ctx *c, uint8_t *M, ARGS);
uint64_t i_comebackRescure__13RivalBodyCtrlFP7CLPointb(Ctx *c, uint8_t *M, ARGS);
uint64_t i_calc__10GeoItemBoxFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_80226f1c(Ctx *c, uint8_t *M, ARGS);
uint64_t i_doItemCtrl__13RivalItemCtrlFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i___ct__11BombStart2DFP7JKRHeap(Ctx *c, uint8_t *M, ARGS);
uint64_t i_doSterrCtrl__13RivalBodyCtrlFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_mode_init__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_mode__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_mode_end__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_setRaceData__9SceneMenuFv(Ctx *c, uint8_t *M, ARGS);
uint64_t i_getPadData__6PadMgrFUcQ26PadMgr12KartPadInputP11KartPadData(Ctx *c, uint8_t *M, ARGS); /* online_game.c */
uint64_t i_titleMenu__10SceneTitleFv(Ctx *c, uint8_t *M, ARGS); /* online_game.c */
uint64_t i_calc__10SceneTitleFv(Ctx *c, uint8_t *M, ARGS);      /* online_game.c */
uint64_t i_getCharSel__9SceneMenuFRiRi(Ctx *c, uint8_t *M, ARGS);
uint64_t i_FUN_801f1cf4(Ctx *c, uint8_t *M, ARGS);
