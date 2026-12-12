def patch_presentation(root, change):
    main = root / 'src/d_main.c'
    renderer = root / 'src/r_main.c'
    change(main, 'void D_DoomLoopTick(void) {', '''void R_FS32CaptureCamera(void);
static int fs32_presentable;
int fs32_fraction = FRACUNIT;

__attribute__((export_name("fs32_render"))) int FS32_Render(int fraction) {
  if (!fs32_presentable) return 0;
  fs32_fraction = fraction;
  D_Display();
  fs32_fraction = FRACUNIT;
  return 1;
}

void D_DoomLoopTick(void) {
  R_FS32CaptureCamera();''')
    change(main, '  // Update display, next frame, with current state.\n  D_Display();',
           '''  fs32_presentable = gamestate == GS_LEVEL && wipegamestate == GS_LEVEL &&
                     !wipe_in_progress && !automapactive && gametic && !menuactive && !paused;
  if (!fs32_presentable) D_Display();''')
    change(renderer, 'void R_SetupFrame(player_t *player) {', '''#include "doomstat.h"
#include "p_local.h"
extern int fs32_fraction;

__attribute__((export_name("fs32_view_angle"))) angle_t FS32_ViewAngle(void) {
  return viewangle;
}

static fixed_t old_x, old_y, old_z;
static angle_t old_angle;
static int old_leveltime;
static mobj_t *old_actor;

void R_FS32CaptureCamera(void) {
  player_t *p = &players[displayplayer];
  old_actor = gamestate == GS_LEVEL ? p->mo : NULL;
  if (!old_actor) return;
  old_x = old_actor->x;
  old_y = old_actor->y;
  old_z = p->viewz;
  old_angle = old_actor->angle;
  old_leveltime = leveltime;
}

static fixed_t FS32_Lerp(fixed_t a, fixed_t b) {
  return a + (((int64_t)b - a) * fs32_fraction >> FRACBITS);
}

void R_SetupFrame(player_t *player) {''')
    change(renderer, '  viewz = player->viewz;', '''  viewz = player->viewz;
  if (fs32_fraction < FRACUNIT && old_actor == player->mo &&
      old_leveltime + 1 == leveltime && !player->mo->reactiontime &&
      (int64_t)viewx - old_x < 64*FRACUNIT && (int64_t)old_x - viewx < 64*FRACUNIT &&
      (int64_t)viewy - old_y < 64*FRACUNIT && (int64_t)old_y - viewy < 64*FRACUNIT) {
    viewx = FS32_Lerp(old_x, viewx);
    viewy = FS32_Lerp(old_y, viewy);
    viewz = FS32_Lerp(old_z, viewz);
    viewangle = old_angle + ((int64_t)(int32_t)(viewangle-old_angle-viewangleoffset) * fs32_fraction >> FRACBITS) + viewangleoffset;
  }''')


    change(root / 'src/r_things.c', 'void R_ProjectSprite(mobj_t *thing) {',
           '''void R_ProjectSprite(mobj_t *thing) {
  // The interpolated first-person camera can trail its own actor by more
  // than the sprite near plane during a forward step.
  if (viewplayer && thing == viewplayer->mo) return;
''')
