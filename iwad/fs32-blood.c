#include "doomdef.h"
#include "doomstat.h"
#include "r_local.h"
#include "w_wad.h"
#include "z_zone.h"
#include "fs32_blood.h"

#define DROPS 256
#define MIST_PUFFS 24
#define MIST_LIFE 8
#define STAINS 64
#define WALL_MARKS 40
#define STAIN_LIFE (35 * 50)
#define DRAW_DISTANCE (768 * FRACUNIT)

typedef struct {
  fixed_t x, y, z;
  fixed_t oldx, oldy, oldz;
  fixed_t vx, vy, vz;
  unsigned life, color, radius, pool, runoff;
} drop_t;

typedef struct {
  fixed_t x, y, rx, ry;
  const sector_t *sector;
  unsigned born, shade, pattern, pool, runoff;
} stain_t;

typedef struct {
  int left, right;
} span_bounds_t;

typedef struct {
  const side_t *side;
  const line_t *line;
  fixed_t along, z, rx, ry;
  unsigned born, pattern;
  fixed_t drip_x, drip_y;
  const sector_t *front, *back;
  unsigned next_drip, supply;
} wall_mark_t;

static wall_mark_t wall_marks[WALL_MARKS];
static const wall_mark_t *wall_visible[WALL_MARKS];
static unsigned next_wall, wall_count, wall_landed, floor_pixels, wall_pixels;
static drop_t drops[DROPS + MIST_PUFFS];
static unsigned next_mist;
typedef struct { int dx, dy; unsigned mist, seed; } tail_t;
static tail_t tails[FS32_BLOOD_VISIBLE];
static unsigned next_pool, runoff_cursor, runoff_spawned, runoff_landed;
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
  runoff_cursor = runoff_spawned = runoff_landed = 0;
  next_pool = next_drop = next_mist = next_stain = clock = spawned = landed = rendered = 0;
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
  if (kind == 6) return runoff_spawned;
  if (kind == 7) return runoff_landed;
  if (kind == 8) return next_mist;
  return rendered;
}

static void choose_colors(void) {
  static const byte rgb[][3] = {
    {245, 50, 30}, {201, 18, 13}, {156, 9, 7},
    {116, 6, 3}, {76, 4, 3}, {42, 4, 3},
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

// Each pellet arrives separately. Keep pellet sprays smaller so a single
// shotgun blast builds several distinct streaks without exhausting the pool.
typedef enum { BULLET, PELLET, MELEE, BLAST, PROJECTILE } impact_t;

static impact_t impact_kind(const mobj_t *inflictor, const mobj_t *source) {
  if (inflictor && (inflictor->type == MT_ROCKET || inflictor->type == MT_BARREL ||
                    inflictor->type == MT_BFG)) return BLAST;
  if (inflictor && (inflictor->flags & MF_MISSILE)) return PROJECTILE;
  if (source && source->player) {
    switch (source->player->readyweapon) {
    case wp_shotgun: case wp_supershotgun: return PELLET;
    case wp_fist: case wp_chainsaw: return MELEE;
    default: break;
    }
  }
  return BULLET;
}

static void impact_mist(const mobj_t *target, unsigned axis, impact_t kind, int gib) {
  const int count = kind == PELLET ? 1 : kind == BLAST || gib ? 5 : 2;
  const fixed_t entry = kind == BLAST ? 0 : 3 * target->radius / 4;
  for (int i = 0; i < count; ++i) {
    drop_t *puff = &drops[DROPS + next_mist++ % MIST_PUFFS];
    // Spread around the impact without changing the larger droplets' random stream.
    const unsigned spread = ((axis + i * FINEANGLES / count) & FINEMASK);
    const fixed_t speed = (kind == BLAST ? 4 : 2) * FRACUNIT;
    puff->x = puff->oldx = target->x - FixedMul(entry, finecosine[axis]) + 2 * finecosine[spread];
    puff->y = puff->oldy = target->y - FixedMul(entry, finesine[axis]) + 2 * finesine[spread];
    puff->z = puff->oldz = target->z + target->height / 2 + (i % 3 - 1) * 3 * FRACUNIT;
    puff->vx = FixedMul(speed, finecosine[spread]);
    puff->vy = FixedMul(speed, finesine[spread]);
    puff->vz = FRACUNIT + i % 2 * (FRACUNIT / 2);
    puff->radius = kind == BLAST ? 10 : 7;
    puff->color = 1;
    puff->life = MIST_LIFE;
  }
}

void FS32_BloodDamage(const mobj_t *target, const mobj_t *inflictor,
                      const mobj_t *source, int damage) {
  if (!enabled || damage <= 0 || (target->flags & MF_NOBLOOD) ||
      target->type == MT_BARREL || !target->subsector) return;
  const impact_t kind = impact_kind(inflictor, source);
  const mobj_t *origin = inflictor ? inflictor : source;
  const int lethal = damage >= target->health;
  const int gib = lethal && target->info->xdeathstate &&
                  damage - target->health > target->info->spawnhealth;
  const fixed_t saved_viewx=viewx, saved_viewy=viewy;
  const unsigned axis = origin && (origin->x != target->x || origin->y != target->y)
      ? R_PointToAngle2(origin->x, origin->y, target->x, target->y) >> ANGLETOFINESHIFT
      : fx_random() & FINEMASK;
  viewx=saved_viewx;
  viewy=saved_viewy;
  impact_mist(target, axis, kind, gib);
  const int force = damage > 96 ? 6 : damage / 16;
  const int count = (kind == PELLET ? 9 : kind == BLAST ? 36 : kind == MELEE ? 19 : 16)
                  + force + (lethal ? 21 : 0) + (gib ? 31 : 0);
  const int energy = kind == BLAST ? 13 : kind == MELEE ? 5 : kind == PELLET ? 8 : 9;
  for (int i = 0; i < count; ++i) {
    drop_t *drop = &drops[next_drop++ % DROPS];
    // A pair of angled jets shows the strike even looking down the attack axis.
    const int fan = (i & 1 ? 1 : -1) * (FINEMASK / 18 + (int)(fx_random() % (FINEMASK / 9)));
    unsigned direction = (axis + fan) & FINEMASK;
    if (kind == BLAST || gib || i % 5 == 0) direction = fx_random() & FINEMASK;
    // Material at the entry surface blows back and sideways. Start outside
    // the victim's central billboard so a head-on shot is visible on contact.
    if (kind != BLAST && (i%3 == 0 || (kind==MELEE && i%2==0)))
      direction = (direction + FINEANGLES / 2) & FINEMASK;
    const fixed_t speed = (3 + fx_random() % (energy+force)) * FRACUNIT;
    drop->radius = i % 5 == 0 ? 4 + (lethal || kind == BLAST) : 2 + fx_random()%2;
    drop->runoff = 0;
    drop->pool = lethal && i == 0;
    const fixed_t spread = (1 + fx_random() % 6) * FRACUNIT;
    drop->x = drop->oldx = target->x + FixedMul(spread, finecosine[direction]);
    drop->y = drop->oldy = target->y + FixedMul(spread, finesine[direction]);
    if (!drop->pool && origin && kind!=BLAST) {
      const fixed_t entry=target->radius*3/4;
      drop->x -= FixedMul(entry,finecosine[axis]); drop->oldx=drop->x;
      drop->y -= FixedMul(entry,finesine[axis]); drop->oldy=drop->y;
    }
    drop->z = drop->oldz = target->z + target->height / 2 +
                           ((int)(fx_random()%15)-7)*FRACUNIT;
    drop->vx = FixedMul(speed, finecosine[direction]);
    drop->vy = FixedMul(speed, finesine[direction]);
    drop->vz = (1 + fx_random() % (kind == BLAST || gib ? 14 : 9))*FRACUNIT;
    if (i % 4 == 0) drop->vz = -drop->vz / 2;
    if (drop->pool) {
      drop->vx = drop->vy = 0;
      drop->vz = -4*FRACUNIT;
      drop->radius = gib ? 6 : 4;
    }
    drop->life = 64;
    drop->color = i % 6 == 0 ? 2 : fx_random() % 2;
    ++spawned;
  }
}

static void leave_stain(const drop_t *drop, const sector_t *sector) {
  if (drop->runoff) {
    ++runoff_landed;
    // Repeated drips feed one puddle at the foot of this wall.
    for (unsigned i = 0; i < STAINS; ++i) {
      stain_t *stain = &stains[i];
      if (!stain->runoff || stain->sector != sector || clock-stain->born >= STAIN_LIFE ||
          stain->x != drop->x || stain->y != drop->y) continue;
      if (stain->rx < 14*FRACUNIT) stain->rx += FRACUNIT;
      if (stain->ry < 10*FRACUNIT) stain->ry += FRACUNIT;
      stain->born=clock;
      ++landed;
      return;
    }
  }
  // Corpses retain a deposit during a volley that displaces ordinary droplets.
  const unsigned slot = drop->pool ? STAINS - 12 + next_pool++ % 12 : next_stain++ % (STAINS - 12);
  stain_t *stain = &stains[slot];
  stain->x = drop->x;
  stain->y = drop->y;
  stain->rx = (drop->pool ? 26 + 2*drop->radius : 4 + drop->radius + fx_random() % 7) * FRACUNIT;
  stain->ry = (drop->pool ? 20 + 2*drop->radius : 3 + drop->radius + fx_random() % 6) * FRACUNIT;
  stain->sector = sector;
  stain->born = clock;
  stain->pool = drop->pool;
  stain->runoff = drop->runoff;
  if (drop->runoff) {
    stain->rx=6*FRACUNIT;
    stain->ry=4*FRACUNIT;
  }
  stain->shade = drop->pool ? 1 : fx_random() % 3;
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
  if (drop->radius < 2 && fx_random() % 3 == 0) return;
  wall_mark_t *mark = &wall_marks[next_wall++ % WALL_MARKS];
  const fixed_t x = drop->x + drop->vx * fraction;
  const fixed_t y = drop->y + drop->vy * fraction;
  const unsigned angle = seg->angle >> ANGLETOFINESHIFT;
  mark->side = seg->sidedef;
  mark->line = seg->linedef;
  mark->along = seg->offset + FixedMul(x - seg->v1->x, finecosine[angle])
                            + FixedMul(y - seg->v1->y, finesine[angle]);
  mark->z = drop->z + drop->vz * fraction;
  mark->rx = (4 + 2*drop->radius + fx_random() % 7) * FRACUNIT;
  mark->ry = (5 + 2*drop->radius + fx_random() % 8) * FRACUNIT;
  mark->born = clock;
  mark->pattern = fx_random();
  mark->front=seg->frontsector;
  mark->back=seg->backsector;
  const int runner=(int)(mark->pattern%11)-5;
  const fixed_t offset=runner*mark->rx/16;
  // Move one map unit onto the impacted side, in front of the wall texture.
  mark->drip_x=x+FixedMul(offset,finecosine[angle])+finesine[angle];
  mark->drip_y=y+FixedMul(offset,finesine[angle])-finecosine[angle];
  mark->supply=drop->radius>=3 ? 3+drop->radius : 0;
  if (R_PointInSubsector(mark->drip_x,mark->drip_y)->sector!=mark->front)
    mark->supply=0;
  mark->next_drip=clock+8+(mark->pattern&15);
  ++wall_landed;
}

// A run on an upper portal wall ends at its lower lip. A free droplet
// continues down the front side to the current floor, including on lifts.
static fixed_t runoff_length(const wall_mark_t *mark) {
  fixed_t bottom=mark->front->floorheight;
  if (mark->back && mark->back->ceilingheight>mark->back->floorheight) {
    if (mark->z>=mark->back->ceilingheight) {
      if (mark->back->ceilingheight>bottom) bottom=mark->back->ceilingheight;
    } else if (mark->z>mark->back->floorheight) return 0;
  }
  const int64_t available=(int64_t)mark->z-bottom;
  if (available<=0 || mark->z>mark->front->ceilingheight) return 0;
  unsigned age=clock-mark->born;
  if(age>210)age=210;
  const fixed_t length=mark->ry/2+age*(FRACUNIT+FRACUNIT/4);
  return length<available ? length : (fixed_t)available;
}

static void tick_wall_drips(void) {
  unsigned released=0;
  for (unsigned i=0;i<WALL_MARKS && released<2;++i) {
    wall_mark_t *mark=&wall_marks[runoff_cursor++%WALL_MARKS];
    if (!mark->supply || clock-mark->born>210 || (int32_t)(clock-mark->next_drip)<0)
      continue;
    const fixed_t length=runoff_length(mark);
    if (!length || R_PointInSubsector(mark->drip_x,mark->drip_y)->sector!=mark->front) {
      mark->supply=0;
      continue;
    }
    const fixed_t z=mark->z-length;
    drop_t *drop=&drops[next_drop++%DROPS];
    *drop=(drop_t){.x=mark->drip_x, .oldx=mark->drip_x, .y=mark->drip_y,
                   .oldy=mark->drip_y, .z=z, .oldz=z, .vz=-FRACUNIT/2,
                   .life=240, .radius=2, .color=1, .runoff=1};
    --mark->supply;
    mark->next_drip=clock+15+(clock-mark->born)/5+(mark->pattern%7);
    ++released;
    ++spawned;
    ++runoff_spawned;
  }
}

void FS32_BloodTick(void) {
  if (!enabled) return;
  ++clock;
  if (next_wall) tick_wall_drips();
  for (int i = 0; i < DROPS + MIST_PUFFS; ++i) {
    drop_t *drop = &drops[i];
    const int mist = i >= DROPS;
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
      if (!mist) leave_wall_mark(hit, drop, fraction);
      drop->vx = drop->vy = 0;
    } else if (newsub != oldsub && solid_boundary(newsub, drop->x, drop->y, nx, ny, nz, &fraction)) {
      drop->vx = drop->vy = 0;
    } else {
      drop->x = nx;
      drop->y = ny;
    }
    const sector_t *sector = R_PointInSubsector(drop->x, drop->y)->sector;
    drop->vx -= drop->vx/18;
    drop->vy -= drop->vy/18;
    drop->z = nz;
    if (mist) drop->vz -= drop->vz / 5;
    else drop->vz -= FRACUNIT * 3 / 4;
    if (drop->z >= sector->ceilingheight) {
      drop->z = sector->ceilingheight - FRACUNIT;
      drop->vz = -FRACUNIT;
    }
    if (drop->z <= sector->floorheight) {
      if (!mist && (drop->runoff || drop->pool || fx_random() % 3 != 0)) leave_stain(drop, sector);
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

// Different seeds mirror and lean a compact connected splash, three fingers,
// and two satellite beads. Coordinates span -16..16 in decal space.
static int splash(int u, int v, unsigned seed) {
  if (seed & 1) u=-u;
  if (seed & 2) v=-v;
  if (seed & 4) { int swap=u; u=v; v=swap; }
  u += v*((int)((seed>>3)&3)-1)/6;
  int r=u*u+v*v;
  unsigned grain=(unsigned)(u+32)*0x45d9f3bu ^ (unsigned)(v+32)*0x119de1f3u ^ seed;
  grain ^= grain >> 16;
  // Break the painted edge into attached flecks, then a sparse outer spray.
  if (r>53 && r<115 && (grain&31)==0) return 0;
  if (r>=102 && r<215 && (grain&15)<3) return 1;
  if (r>=215 && r<295 && (grain&63)==0) return 1;
  if (r<74 || (u+4)*(u+4)+(v-3)*(v-3)<46) return 2;
  if (r<124 && ((u*191u ^ v*213u ^ seed)&15)>4) return 1;
  if ((u>3 && u<15 && (v+u/2)*(v+u/2)<(15-u)) ||
      (v>4 && v<15 && (u-v/3)*(u-v/3)<(17-v)) ||
      (u<0 && u>-15 && (v-u/3)*(v-u/3)<(15+u))) return 1;
  return (u+12)*(u+12)+(v-8)*(v-8)<5 || (u-12)*(u-12)+(v-7)*(v-7)<4;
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
    const unsigned age=clock-stain->born;
    const int growth=stain->pool && age<42 ? 22+age/2 : 43;
    const fixed_t rx=(int64_t)stain->rx*growth/43, ry=(int64_t)stain->ry*growth/43;
    const int shade = stain->shade + (age >= STAIN_LIFE/2);
    for (int column = left; column <= right; ++column, x += ds_xstep, y -= ds_ystep) {
      if (x < -rx || x > rx || y < -ry || y > ry) continue;
      const int u = x * 16 / rx, v = y * 16 / ry;
      const int shape=splash(u,v,stain->pattern);
      if (shape && R_PointInSubsector(stain->x + x, stain->y + y)->sector == stain->sector) {
        const int glint=age<100 && u>-6 && u<0 && v==-4 && shade>0;
        ink(column, ds_y, ds_colormap[colors[shade + (shape==1) - glint]]);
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
    const int age = clock - mark->born;
    const int drip = age < 45 ? age : 45;
    const int runner = (int)(mark->pattern%11)-5;
    const int offset = u-runner;
    const int side_runner = runner<0 ? runner+7 : runner-7;
    const int main_run = offset*offset<3;
    const int side_run = u==side_runner;
    const int long_trail = mark->rx>=10*FRACUNIT && (main_run || side_run);
    fixed_t length = long_trail ? runoff_length(mark) : 0;
    if (side_run) length=(int64_t)length*(9+(mark->pattern&7))/24;
    int64_t end = center+height+(int64_t)height*drip/32;
    const int64_t tip=center+((int64_t)length*scale>>FRACBITS);
    if (tip>end) end=tip;
    int last=end>>FRACBITS;
    if (first < dc_yl) first = dc_yl;
    if (last > dc_yh) last = dc_yh;
    const unsigned dry = clock - mark->born >= STAIN_LIFE / 2;
    for (int y = first; y <= last; ++y) {
      const int v = (((int64_t)y * FRACUNIT - center) * 16) / height;
      const int shape = v >= -16 && v <= 16 ? splash(u,v,mark->pattern) : 0;
      const int trail = v>3 && ((long_trail && (int64_t)y*FRACUNIT<=tip) || (v<15+drip/2 && offset*offset<(v<15?6:3)) ||
                               (v<10+drip/3 && u==-runner-3));
      if (shape || trail) {
        const unsigned mottling=((unsigned)(u+24)*137u ^ (unsigned)(v+24)*269u ^ mark->pattern);
        const int shade=1+dry+(shape==1 || trail)+(shape==2 && (mottling&7)<2);
        ink(dc_x, y, dc_colormap[colors[shade]]);
        ++wall_pixels;
      }
    }
  }
}

int FS32_BloodSprites(vissprite_t *sprites) {
  if (!enabled) return 0;
  int count = 0;
  // Reserve a small share of the visible list for recent impact clouds.
  const unsigned mist_count = next_mist < MIST_PUFFS ? next_mist : MIST_PUFFS;
  const unsigned drop_count = next_drop < DROPS ? next_drop : DROPS;
  for (unsigned i = 0; i < mist_count + drop_count && count < FS32_BLOOD_VISIBLE; ++i) {
    const int mist = i < mist_count;
    const unsigned slot = mist ? DROPS + (next_mist - 1 - i) % MIST_PUFFS :
                                 (next_drop - 1 - (i - mist_count)) % DROPS;
    const drop_t *drop = &drops[slot];
    if (!drop->life) continue;
    const fixed_t x = lerp(drop->oldx, drop->x), y = lerp(drop->oldy, drop->y);
    const fixed_t z = lerp(drop->oldz, drop->z);
    int64_t side, depth;
    if (!project(x, y, &side, &depth)) continue;
    const int cx = project_x(side, depth), cy = project_y(z, depth);
    fixed_t scale = ((int64_t)projection << FRACBITS) / depth;
    const unsigned world_radius = drop->radius + (mist ? MIST_LIFE-drop->life : 0);
    int radius = (int)((int64_t)scale * world_radius >> FRACBITS);
    const int limit = mist ? 20 : 8;
    if (radius < 1) radius = 1;
    if (radius > limit) radius = limit;
    int tx = 0, ty = 0;
    int64_t os, od;
    if (!mist && project(x-drop->vx/2,y-drop->vy/2,&os,&od)) {
      tx = project_x(os,od)-cx;
      ty = project_y(z-drop->vz/2,od)-cy;
      // Limit near-camera trails so close hits do not obscure aim.
      if (tx < -14) tx=-14;
      if (tx > 14) tx=14;
      if (ty < -14) ty=-14;
      if (ty > 14) ty=14;
    }
    const int left = cx-radius+(tx<0?tx:0), right = cx+radius+(tx>0?tx:0);
    if (right < 0 || left >= viewwidth || cy+radius+(ty>0?ty:0)<0 ||
        cy-radius+(ty<0?ty:0)>=viewheight) continue;
    tails[count] = (tail_t){tx,ty,mist ? drop->life : 0,slot*137u};
    vissprite_t *sprite = &sprites[count];
    sprite->patch = -1-count++;
    sprite->x1 = left < 0 ? 0 : left;
    sprite->x2 = right >= viewwidth ? viewwidth - 1 : right;
    sprite->scale = scale << detailshift;
    sprite->gx = x;
    sprite->gy = y;
    sprite->gz = z - (fixed_t)world_radius*FRACUNIT;
    sprite->gzt = z + (fixed_t)world_radius*FRACUNIT;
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
  const tail_t tail = tails[-1-sprite->patch];
  const int length = tail.dx*tail.dx + tail.dy*tail.dy;
  for (int x = sprite->x1; x <= sprite->x2; ++x) {
    int first = cy - radius + (tail.dy<0 ? tail.dy : 0);
    int last = cy + radius + (tail.dy>0 ? tail.dy : 0);
    if (first <= mceilingclip[x]) first = mceilingclip[x] + 1;
    if (last >= mfloorclip[x]) last = mfloorclip[x] - 1;
    for (int y = first; y <= last; ++y) {
      const int dx=x-center, dy=y-cy;
      if (tail.mist) {
        const int squared = dx*dx + dy*dy;
        if (squared >= radius*radius) continue;
        unsigned grain = (unsigned)(dx + 20)*0x045d9f3bu ^ (unsigned)(dy+20)*0x119de1f3u ^ tail.seed;
        grain ^= grain >> 16;
        const unsigned density = 13 * tail.mist * (radius*radius-squared) / (radius*radius);
        if ((grain&255) < density)
          ink(x, y, sprite->colormap[colors[(grain>>8)&1]]);
        continue;
      }
      int t = length ? 16*(dx*tail.dx + dy*tail.dy)/length : 0;
      if(t<0)t=0;
      if(t>16)t=16;
      const int ex=16*dx-t*tail.dx, ey=16*dy-t*tail.dy;
      const int width=radius*(16-t/2)+4;
      if(ex*ex+ey*ey>width*width)continue;
      const int shade = sprite->mobjflags + (ey>2 || t>12);
      ink(x, y, sprite->colormap[colors[shade]]);
    }
  }
}
