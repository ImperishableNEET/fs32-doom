#include "doomdef.h"
#include "doomstat.h"
#include "r_local.h"
#include "w_wad.h"
#include "z_zone.h"
#include "fs32_blood.h"

#define DROPS 160
#define STAINS 64
#define WALL_MARKS 40
#define STAIN_LIFE (35 * 28)
#define DRAW_DISTANCE (768 * FRACUNIT)

typedef struct {
  fixed_t x, y, z;
  fixed_t oldx, oldy, oldz;
  fixed_t vx, vy, vz;
  unsigned life, color;
} drop_t;

typedef struct {
  fixed_t x, y, rx, ry;
  const sector_t *sector;
  unsigned born, shade, pattern;
} stain_t;

typedef struct {
  int left, right;
} span_bounds_t;

typedef struct {
  const side_t *side;
  const line_t *line;
  fixed_t along, z, rx, ry;
  unsigned born, pattern;
} wall_mark_t;

static wall_mark_t wall_marks[WALL_MARKS];
static const wall_mark_t *wall_visible[WALL_MARKS];
static unsigned next_wall, wall_count, wall_landed, floor_pixels, wall_pixels;
static drop_t drops[DROPS];
static stain_t stains[STAINS];
static span_bounds_t bounds[STAINS];
static uint64_t stain_rows[SCREENHEIGHT];
static unsigned next_drop, next_stain, clock;
static uint32_t random_state;
static unsigned spawned, landed, rendered;
static byte colors[6];
static int enabled = 1, palette_ready;

extern byte *ylookup[];
extern int columnofs[];
extern int fs32_fraction;

static unsigned fx_random(void) {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 17;
  random_state ^= random_state << 5;
  return random_state;
}

void FS32_BloodReset(void) {
  memset(drops, 0, sizeof(drops));
  memset(stains, 0, sizeof(stains));
  memset(stain_rows, 0, sizeof(stain_rows));
  memset(wall_marks, 0, sizeof(wall_marks));
  next_wall = wall_count = wall_landed = floor_pixels = wall_pixels = 0;
  next_drop = next_stain = clock = spawned = landed = rendered = 0;
  random_state = 0xad30e417u;
}

__attribute__((export_name("fs32_blood"))) void FS32_BloodEnable(int value) {
  if (enabled == !!value) return;
  enabled = !!value;
  FS32_BloodReset();
}

__attribute__((export_name("fs32_blood_stats"))) unsigned FS32_BloodStats(int kind) {
  if (kind == 0) return spawned;
  if (kind == 1) return landed;
  if (kind == 3) return wall_landed;
  if (kind == 4) return floor_pixels;
  if (kind == 5) return wall_pixels;
  return rendered;
}

static void choose_colors(void) {
  static const byte rgb[][3] = {
    {204, 34, 22}, {153, 23, 15}, {113, 13, 9},
    {81, 9, 6}, {55, 7, 4}, {36, 5, 3},
  };
  const byte *palette = W_CacheLumpName("PLAYPAL", PU_CACHE);
  for (int shade = 0; shade < 6; ++shade) {
    int best = 3 * 256 * 256;
    for (int index = 0; index < 256; ++index) {
      int r = palette[index * 3] - rgb[shade][0];
      int g = palette[index * 3 + 1] - rgb[shade][1];
      int b = palette[index * 3 + 2] - rgb[shade][2];
      int distance = r*r + g*g + b*b;
      if (distance < best) {
        best = distance;
        colors[shade] = index;
      }
    }
  }
  palette_ready = 1;
}

void FS32_BloodDamage(const mobj_t *target, const mobj_t *origin, int damage) {
  if (!enabled || damage <= 0 || (target->flags & MF_NOBLOOD) ||
      target->type == MT_BARREL || !target->subsector)
    return;

  // Use an independent random stream and keep particles out of Doom's thinker list.
  const int64_t dx = origin ? (int64_t)target->x - origin->x : 0;
  const int64_t dy = origin ? (int64_t)target->y - origin->y : 0;
  const int64_t magnitude = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
  const int count = damage >= target->health ?
      (damage >= 80 ? 24 : 16) : (damage >= 30 ? 12 : 5 + damage / 7);
  for (int i = 0; i < count; ++i) {
    drop_t *drop = &drops[next_drop++ % DROPS];
    unsigned direction = fx_random() & FINEMASK;
    fixed_t speed = (2 + fx_random() % 5) * FRACUNIT;
    drop->x = drop->oldx = target->x;
    drop->y = drop->oldy = target->y;
    drop->z = drop->oldz = target->z + target->height / 2 +
                         ((int)(fx_random() % 9) - 4) * FRACUNIT;
    drop->vx = FixedMul(speed, finecosine[direction]);
    drop->vy = FixedMul(speed, finesine[direction]);
    if (magnitude) {
      drop->vx += dx * (3 * FRACUNIT) / magnitude;
      drop->vy += dy * (3 * FRACUNIT) / magnitude;
    }
    drop->vz = (3 + fx_random() % 6) * FRACUNIT;
    if (i % 5 == 0) drop->vz = -drop->vz / 2;
    drop->life = 42;
    drop->color = fx_random() % 3;
    ++spawned;
  }
}

static void leave_stain(const drop_t *drop, const sector_t *sector) {
  // A thin scatter around the downpour, with irregular darkening over time.
  stain_t *stain = &stains[next_stain++ % STAINS];
  stain->x = drop->x;
  stain->y = drop->y;
  stain->rx = (4 + fx_random() % 8) * FRACUNIT;
  stain->ry = (4 + fx_random() % 7) * FRACUNIT;
  stain->sector = sector;
  stain->born = clock;
  stain->shade = 2 + fx_random() % 2;
  stain->pattern = fx_random();
  ++landed;
}

// A solid subsector boundary can leave the BSP point query in the same
// subsector. Inspect its segs too. Crossing tests use local differences to
// preserve precision across the whole fixed-point map.
static const seg_t *solid_boundary(const subsector_t *sub, fixed_t x, fixed_t y,
                                   fixed_t nx, fixed_t ny, fixed_t z, double *fraction) {
  if (x == nx && y == ny) return 0;
  const seg_t *nearest = NULL;
  const double dx = (double)nx - x, dy = (double)ny - y;
  for (int i = 0; i < sub->numlines; ++i) {
    const seg_t *seg = &segs[sub->firstline + i];
    if (seg->backsector && z > seg->backsector->floorheight &&
        z < seg->backsector->ceilingheight)
      continue;
    const double sx = (double)seg->v2->x - seg->v1->x;
    const double sy = (double)seg->v2->y - seg->v1->y;
    const double tx = (double)seg->v1->x - x, ty = (double)seg->v1->y - y;
    const double det = dx * sy - dy * sx;
    if (det == 0) continue;
    const double a = (tx * sy - ty * sx) / det;
    const double b = (tx * dy - ty * dx) / det;
    if (a > 0 && a <= *fraction && b >= 0 && b <= 1) {
      nearest = seg;
      *fraction = a;
    }
  }
  return nearest;
}

static void leave_wall_mark(const seg_t *seg, const drop_t *drop, double fraction) {
  if (fx_random() % 2 == 0) return;
  wall_mark_t *mark = &wall_marks[next_wall++ % WALL_MARKS];
  const fixed_t x = drop->x + drop->vx * fraction;
  const fixed_t y = drop->y + drop->vy * fraction;
  const unsigned angle = seg->angle >> ANGLETOFINESHIFT;
  mark->side = seg->sidedef;
  mark->line = seg->linedef;
  mark->along = seg->offset + FixedMul(x - seg->v1->x, finecosine[angle])
                            + FixedMul(y - seg->v1->y, finesine[angle]);
  mark->z = drop->z + drop->vz * fraction;
  mark->rx = (3 + fx_random() % 7) * FRACUNIT;
  mark->ry = (5 + fx_random() % 9) * FRACUNIT;
  mark->born = clock;
  mark->pattern = fx_random();
  ++wall_landed;
}

void FS32_BloodTick(void) {
  if (!enabled) return;
  ++clock;
  for (int i = 0; i < DROPS; ++i) {
    drop_t *drop = &drops[i];
    if (!drop->life || !--drop->life) continue;
    drop->oldx = drop->x;
    drop->oldy = drop->y;
    drop->oldz = drop->z;
    const fixed_t nx = drop->x + drop->vx, ny = drop->y + drop->vy;
    const fixed_t nz = drop->z + drop->vz;
    const subsector_t *oldsub = R_PointInSubsector(drop->x, drop->y);
    const subsector_t *newsub = R_PointInSubsector(nx, ny);
    double fraction = 1;
    const seg_t *hit = solid_boundary(oldsub, drop->x, drop->y, nx, ny, nz, &fraction);
    if (hit) {
      leave_wall_mark(hit, drop, fraction);
      drop->vx = drop->vy = 0;
    } else if (newsub != oldsub && solid_boundary(newsub, drop->x, drop->y, nx, ny, nz, &fraction)) {
      drop->vx = drop->vy = 0;
    } else {
      drop->x = nx;
      drop->y = ny;
    }
    const sector_t *sector = R_PointInSubsector(drop->x, drop->y)->sector;
    drop->z = nz;
    drop->vz -= FRACUNIT * 3 / 4;
    if (drop->z >= sector->ceilingheight) {
      drop->z = sector->ceilingheight - FRACUNIT;
      drop->vz = -FRACUNIT;
    }
    if (drop->z <= sector->floorheight) {
      if (fx_random() % 3 != 0) leave_stain(drop, sector);
      drop->life = 0;
    }
  }
}

static fixed_t lerp(fixed_t old, fixed_t now) {
  return old + (((int64_t)now - old) * fs32_fraction >> FRACBITS);
}

static int project(fixed_t x, fixed_t y, int64_t *side, int64_t *depth) {
  int64_t dx = (int64_t)x - viewx, dy = (int64_t)y - viewy;
  *depth = (dx * viewcos + dy * viewsin) >> FRACBITS;
  *side = (dx * viewsin - dy * viewcos) >> FRACBITS;
  return *depth >= 4 * FRACUNIT && *depth < DRAW_DISTANCE;
}

static int project_x(int64_t side, int64_t depth) {
  return (centerxfrac + side * projection / depth) >> FRACBITS;
}

static int project_y(fixed_t z, int64_t depth) {
  return (centeryfrac - ((int64_t)z - viewz) * (projection << detailshift) / depth) >> FRACBITS;
}

void FS32_BloodPrepare(void) {
  if (!enabled) return;
  if (!palette_ready) choose_colors();
  memset(stain_rows, 0, sizeof(stain_rows));
  for (unsigned i = 0; i < STAINS; ++i) {
    const stain_t *stain = &stains[i];
    if (!stain->sector || clock - stain->born >= STAIN_LIFE ||
        stain->sector->floorheight >= viewz)
      continue;

    int64_t side, depth;
    project(stain->x, stain->y, &side, &depth);
    const int radius = stain->rx + stain->ry;
    if (depth + radius < 4 * FRACUNIT || depth - radius > DRAW_DISTANCE)
      continue;
    int left = 0, right = viewwidth - 1, first = centery + 1, last = viewheight - 1;
    if (depth > radius + 4 * FRACUNIT) {
      int x0 = project_x(side - radius, depth - radius);
      int x1 = project_x(side - radius, depth + radius);
      int x2 = project_x(side + radius, depth - radius);
      int x3 = project_x(side + radius, depth + radius);
      left = (x0 < x1 ? x0 : x1) - 2;
      right = (x2 > x3 ? x2 : x3) + 2;
      if (left < 0) left = 0;
      if (right >= viewwidth) right = viewwidth - 1;
      if (left > right) continue;
      first = project_y(stain->sector->floorheight, depth + radius) - 2;
      last = project_y(stain->sector->floorheight, depth - radius) + 2;
      if (first < centery + 1) first = centery + 1;
      if (last >= viewheight) last = viewheight - 1;
    }
    bounds[i] = (span_bounds_t){left, right};
    for (int row = first; row <= last; ++row)
      stain_rows[row] |= UINT64_C(1) << i;
  }
}

static void ink(int x, int y, byte color) {
  byte *dest = ylookup[y] + columnofs[x << detailshift];
  dest[0] = color;
  if (detailshift) dest[1] = color;
  ++rendered;
}

void FS32_BloodFloor(fixed_t worldz, int y, int x1, int x2) {
  if (!enabled || y <= centery) return;
  uint64_t candidates = stain_rows[y];
  while (candidates) {
    int i = __builtin_ctzll(candidates);
    candidates &= candidates - 1;
    const stain_t *stain = &stains[i];
    if (stain->sector->floorheight != worldz) continue;
    int left = bounds[i].left > x1 ? bounds[i].left : x1;
    int right = bounds[i].right < x2 ? bounds[i].right : x2;
    if (left > right) continue;

    int64_t x = (int64_t)ds_xfrac + (int64_t)ds_xstep * (left - x1) - stain->x;
    int64_t y = -(int64_t)ds_yfrac - (int64_t)ds_ystep * (left - x1) - stain->y;
    const int shade = stain->shade + (clock - stain->born >= STAIN_LIFE / 2);
    for (int column = left; column <= right; ++column, x += ds_xstep, y -= ds_ystep) {
      if (x < -stain->rx || x > stain->rx || y < -stain->ry || y > stain->ry)
        continue;
      const unsigned u = ((int)x + stain->rx) * 16 / stain->rx;
      const unsigned v = ((int)y + stain->ry) * 16 / stain->ry;
      const int du = (int)u - 16, dv = (int)v - 16;
      const unsigned shape = (u * 193u ^ v * 197u ^ stain->pattern) & 31;
      if (du*du + dv*dv < 160 + 5 * shape && shape > 2 &&
          R_PointInSubsector(stain->x + x, stain->y + y)->sector == stain->sector) {
        ink(column, ds_y, ds_colormap[colors[shade + (shape < 11)]]);
        ++floor_pixels;
      }
    }
  }
}

void FS32_BloodWallBegin(const seg_t *seg) {
  wall_count = 0;
  if (!enabled || !next_wall) return;
  for (int i = 0; i < WALL_MARKS; ++i) {
    const wall_mark_t *mark = &wall_marks[i];
    if (mark->line == seg->linedef && mark->side == seg->sidedef &&
        clock - mark->born < STAIN_LIFE)
      wall_visible[wall_count++] = mark;
  }
}

void FS32_BloodWall(fixed_t along, fixed_t scale) {
  if (!wall_count) return;
  for (unsigned i = 0; i < wall_count; ++i) {
    const wall_mark_t *mark = wall_visible[i];
    const int64_t dx = (int64_t)along - mark->along;
    if (dx < -mark->rx || dx > mark->rx) continue;
    const int u = (int)dx * 16 / mark->rx;
    const int64_t center = centeryfrac - (((int64_t)mark->z - viewz) * scale >> FRACBITS);
    const fixed_t height = FixedMul(mark->ry, scale);
    if (!height) continue;
    int first = (center - height) >> FRACBITS;
    int last = (center + height) >> FRACBITS;
    if (first < dc_yl) first = dc_yl;
    if (last > dc_yh) last = dc_yh;
    const unsigned dry = clock - mark->born >= STAIN_LIFE / 2;
    for (int y = first; y <= last; ++y) {
      const int v = (((int64_t)y * FRACUNIT - center) * 16) / height;
      const unsigned shape = ((u + 16) * 193u ^ (v + 16) * 197u ^ mark->pattern) & 31;
      if (u*u + v*v < 160 + 5 * shape && shape > 4) {
        ink(dc_x, y, dc_colormap[colors[2 + dry + (shape < 13)]]);
        ++wall_pixels;
      }
    }
  }
}

int FS32_BloodSprites(vissprite_t *sprites) {
  if (!enabled) return 0;
  int count = 0;
  // Latest drops take priority under heavy fire.
  for (unsigned i = 0; i < DROPS && i < next_drop && count < FS32_BLOOD_VISIBLE; ++i) {
    const drop_t *drop = &drops[(next_drop - 1 - i) % DROPS];
    if (!drop->life) continue;
    const fixed_t x = lerp(drop->oldx, drop->x), y = lerp(drop->oldy, drop->y);
    const fixed_t z = lerp(drop->oldz, drop->z);
    int64_t side, depth;
    if (!project(x, y, &side, &depth)) continue;
    const int cx = project_x(side, depth), cy = project_y(z, depth);
    fixed_t scale = ((int64_t)projection << FRACBITS) / depth;
    int radius = (scale * (1 + (drop->color == 0)) >> FRACBITS);
    if (radius > 6) radius = 6;
    if (cx + radius < 0 || cx - radius >= viewwidth ||
        cy + radius + 1 < 0 || cy - radius >= viewheight) continue;

    vissprite_t *sprite = &sprites[count++];
    sprite->patch = -1;
    sprite->x1 = cx - radius < 0 ? 0 : cx - radius;
    sprite->x2 = cx + radius >= viewwidth ? viewwidth - 1 : cx + radius;
    sprite->scale = scale << detailshift;
    sprite->gx = x;
    sprite->gy = y;
    sprite->gz = z - FRACUNIT;
    sprite->gzt = z + FRACUNIT;
    sprite->startfrac = cx;
    sprite->texturemid = cy;
    sprite->xiscale = radius;
    sprite->mobjflags = drop->color;
    int light = (R_PointInSubsector(x, y)->sector->lightlevel >> LIGHTSEGSHIFT) + extralight;
    int distance = sprite->scale >> LIGHTSCALESHIFT;
    if (light < 0) light = 0;
    if (light >= LIGHTLEVELS) light = LIGHTLEVELS - 1;
    if (distance >= MAXLIGHTSCALE) distance = MAXLIGHTSCALE - 1;
    sprite->colormap = fixedcolormap ? fixedcolormap : scalelight[light][distance];
  }
  return count;
}

void FS32_BloodDraw(const vissprite_t *sprite) {
  const int center = sprite->startfrac, cy = sprite->texturemid, radius = sprite->xiscale;
  for (int x = sprite->x1; x <= sprite->x2; ++x) {
    int edge = x > center ? x - center : center - x;
    int first = cy - radius + edge / 2;
    int last = cy + radius + 1 - edge;
    if (first <= mceilingclip[x]) first = mceilingclip[x] + 1;
    if (last >= mfloorclip[x]) last = mfloorclip[x] - 1;
    for (int y = first; y <= last; ++y) {
      int shade = sprite->mobjflags + (y > cy);
      ink(x, y, sprite->colormap[colors[shade]]);
    }
  }
}
