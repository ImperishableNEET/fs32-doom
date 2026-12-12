#include <stddef.h>

#include "doomdef.h"
#include "doomstat.h"
#include "p_local.h"
#include "r_local.h"
#include "w_wad.h"
#include "z_zone.h"
#include "fs32_blood.h"

#define DROPS 256
#define MIST_PUFFS 24
#define MIST_LIFE 8
#define STAINS 64
#define WALL_MARKS 40
#define WALL_BUCKETS 64
#define CEILING_MARKS 24
#define CEILING_LIFE (35 * 18)
#define CORPSE_POOLS 12
#define PENDING_POOLS 64
#define WET_PATCHES 3
#define WET_LIFE 42
#define STAIN_LIFE (35 * 50)
#define DRAW_DISTANCE (768 * FRACUNIT)
#define SPLASH_VARIANTS 32
#define SPLASH_RADIUS 32
#define SPLASH_SIZE (2 * SPLASH_RADIUS + 1)
#define BLEND_CACHE_BITS 12

typedef struct {
  fixed_t x, y, z;
  fixed_t oldx, oldy, oldz;
  fixed_t vx, vy, vz;
  unsigned life, color, radius, runoff, direction, sheet, fragment;
} drop_t;

typedef struct {
  fixed_t x, y, rx, ry;
  const sector_t *sector;
  unsigned born, shade, pattern, pool, runoff, spilled, depth;
} stain_t;

typedef struct {
  fixed_t x, y, radius;
  unsigned born;
} wet_patch_t;

static struct {
  wet_patch_t patches[WET_PATCHES];
  unsigned next;
} pool_wetness[CORPSE_POOLS];

static struct {
  const mobj_t *corpse;
  unsigned radius;
} pending_pools[PENDING_POOLS];
static unsigned pending_count, pool_wettings;

typedef struct {
  int left, right;
} span_bounds_t;

typedef struct {
  const side_t *side;
  const line_t *line;
  fixed_t along, z, rx, ry;
  unsigned born, last_hit, pattern, directional;
  fixed_t drip_x, drip_y;
  const sector_t *front, *back;
  unsigned next_drip, supply, stair;
  fixed_t bead_length;
} wall_mark_t;

static unsigned glancing_hits, joined_runs, stair_runs, stair_landings;
static wall_mark_t wall_marks[WALL_MARKS];
static uint64_t wall_by_side[WALL_BUCKETS];

static unsigned wall_bucket(const side_t *side) {
  return (unsigned)(side - sides) % WALL_BUCKETS;
}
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
static stain_t ceiling_marks[CEILING_MARKS];
static span_bounds_t ceiling_bounds[CEILING_MARKS];
static uint64_t ceiling_rows[SCREENHEIGHT];
static struct { unsigned next, supply; } ceiling_emitters[CEILING_MARKS];
static unsigned next_ceiling, ceiling_cursor, ceiling_hits, ceiling_drops, ceiling_landings, ceiling_pixels;
static unsigned next_drop, next_stain, clock;
static uint32_t random_state;
static unsigned spawned, landed, rendered;
static byte colors[6];
static byte blood_palette[256 * 3];
static uint32_t blend_cache[1 << BLEND_CACHE_BITS];
static int enabled = 1, palette_ready;
static byte splash_masks[SPLASH_VARIANTS][SPLASH_SIZE][SPLASH_SIZE];
static byte sweep_masks[SPLASH_VARIANTS][SPLASH_SIZE][SPLASH_SIZE];
static int splash_masks_ready;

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
  memset(pool_wetness, 0, sizeof(pool_wetness));
  pending_count = pool_wettings = 0;
  memset(stain_rows, 0, sizeof(stain_rows));
  glancing_hits = joined_runs = stair_runs = stair_landings = 0;
  memset(wall_marks, 0, sizeof(wall_marks));
  memset(wall_by_side, 0, sizeof(wall_by_side));
  memset(ceiling_marks, 0, sizeof(ceiling_marks));
  memset(ceiling_emitters, 0, sizeof(ceiling_emitters));
  memset(ceiling_rows, 0, sizeof(ceiling_rows));
  next_ceiling=ceiling_cursor=ceiling_hits=ceiling_drops=ceiling_landings=ceiling_pixels=0;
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
  if (kind == 9) return ceiling_hits;
  if (kind == 10) return ceiling_drops;
  if (kind == 11) return ceiling_landings;
  if (kind == 12) return ceiling_pixels;
  if (kind == 13) return next_pool;
  if (kind == 14) return pool_wettings;
  if (kind == 15) return glancing_hits;
  if (kind == 16) return joined_runs;
  if (kind == 17) return stair_runs;
  if (kind == 18) return stair_landings;
  return rendered;
}

static void choose_colors(void) {
  static const byte rgb[][3] = {
    {224, 41, 26}, {174, 24, 15}, {127, 16, 11},
    {91, 12, 9}, {61, 9, 7}, {37, 7, 6},
  };
  const byte *palette = W_CacheLumpName("PLAYPAL", PU_CACHE);
  memcpy(blood_palette,palette,sizeof(blood_palette));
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
typedef enum { BULLET, PELLET, MELEE, BLAST, ENERGY, TELEFRAG, PROJECTILE, SAW, RAPID, PLASMA, HAZARD } impact_t;

static const mobj_t *special_target;
static impact_t special_kind;

void FS32_SpecialDamage(mobj_t *target, mobj_t *source, int damage, int telefrag) {
  const mobj_t *previous = special_target;
  const impact_t previous_kind = special_kind;
  special_target = target;
  special_kind = telefrag ? TELEFRAG : ENERGY;
  P_DamageMobj(target, source, source, damage);
  special_target = previous;
  special_kind = previous_kind;
}

typedef struct {
  mobj_t *target;
  fixed_t x, y, z;
} trace_contact_t;

static trace_contact_t trace_contact;

void FS32_TraceDamage(mobj_t *target, mobj_t *source, int damage, fixed_t x, fixed_t y, fixed_t z) {
  const trace_contact_t previous = trace_contact;
  trace_contact = (trace_contact_t){target,x,y,z};
  P_DamageMobj(target, source, source, damage);
  trace_contact = previous;
}

static impact_t impact_kind(const mobj_t *inflictor, const mobj_t *source) {
  if (!inflictor) return HAZARD;
  if (inflictor->type == MT_FIRE) return BLAST;
  if (inflictor->type == MT_PLASMA || inflictor->type == MT_ARACHPLAZ) return PLASMA;
  if ((inflictor->type == MT_ROCKET || inflictor->type == MT_BARREL)) return BLAST;
  if (inflictor && inflictor->type == MT_BFG) return ENERGY;
  if (inflictor && (inflictor->flags & MF_MISSILE)) return PROJECTILE;
  if (source && source->player) {
    switch (source->player->readyweapon) {
    case wp_shotgun: case wp_supershotgun: return PELLET;
    case wp_fist: return MELEE;
    case wp_chainsaw: return SAW;
    case wp_chaingun: return RAPID;
    default: break;
    }
  }
  if (source && source == inflictor && !source->player) {
    switch (source->type) {
    case MT_SHOTGUY: return PELLET;
    case MT_CHAINGUY: case MT_SPIDER: return RAPID;
    case MT_TROOP: case MT_HEAD: case MT_BRUISER: case MT_KNIGHT:
    case MT_SERGEANT: case MT_SHADOWS: case MT_UNDEAD: case MT_SKULL: return MELEE;
    default: break;
    }
  }
  return BULLET;
}

static void impact_mist(fixed_t x, fixed_t y, fixed_t z, unsigned axis, impact_t kind, int gib) {
  const int count = kind == PELLET ? 1 : kind == ENERGY ? 4 : kind == BLAST || gib ? 7 : 2;
  const sector_t *sector = R_PointInSubsector(x,y)->sector;
  for (int i = 0; i < count; ++i) {
    drop_t *puff = &drops[DROPS + next_mist++ % MIST_PUFFS];
    // Spread around the impact without changing the larger droplets' random stream.
    const unsigned spread = ((axis + i * FINEANGLES / count) & FINEMASK);
    const fixed_t speed = (kind == BLAST ? 4 : 2) * FRACUNIT;
    puff->x = x + 2 * finecosine[spread];
    puff->y = y + 2 * finesine[spread];
    if (R_PointInSubsector(puff->x,puff->y)->sector != sector) {
      puff->x = x;
      puff->y = y;
    }
    puff->oldx = puff->x;
    puff->oldy = puff->y;
    puff->z = puff->oldz = z + (i % 3 - 1) * 3 * FRACUNIT;
    puff->vx = FixedMul(speed, finecosine[spread]);
    puff->vy = FixedMul(speed, finesine[spread]);
    puff->vz = (kind == ENERGY ? 4 : 1)*FRACUNIT + i % 2 * (FRACUNIT / 2);
    puff->radius = kind == BLAST ? 14 : kind == ENERGY ? 11 : 7;
    puff->color = kind == BLAST || kind == ENERGY ? 2 : 1;
    puff->life = MIST_LIFE;
  }
}

void FS32_BloodDamage(const mobj_t *target, const mobj_t *inflictor,
                      const mobj_t *source, int damage) {
  if (!enabled || damage <= 0 || (target->flags & MF_NOBLOOD) ||
      target->type == MT_BARREL || !target->subsector) return;
  const impact_t kind = target == special_target ? special_kind : impact_kind(inflictor, source);
  const int explosive = kind == BLAST || kind == ENERGY || kind == TELEFRAG;
  const int killing_blow = damage >= target->health;
  const player_t *attacker = source ? source->player : NULL;
  const int power_punch = kind == MELEE && attacker && attacker->readyweapon == wp_fist &&
      attacker->powers[pw_strength] && (killing_blow || damage >= 80);
  const int close_volley = kind == PELLET && attacker && attacker->readyweapon == wp_supershotgun &&
      killing_blow && target->info->spawnhealth <= 100 &&
      P_AproxDistance(source->x-target->x,source->y-target->y) <= 128*FRACUNIT;
  const int heavy = explosive && (killing_blow || (damage >= 48 &&
      (int64_t)damage*3 >= target->info->spawnhealth));
  const mobj_t *origin = inflictor ? inflictor : source;
  const int lethal = killing_blow;
  const int gib = lethal && target->info->xdeathstate &&
                  damage - target->health > target->info->spawnhealth;
  if (lethal && pending_count < PENDING_POOLS) {
    pending_pools[pending_count].corpse = target;
    const unsigned body = target->radius > 44*FRACUNIT ? 44 : target->radius / FRACUNIT;
    pending_pools[pending_count++].radius = body + (gib ? 15 : heavy ? 9 : 0);
  }
  const fixed_t saved_viewx=viewx, saved_viewy=viewy;
  const unsigned axis = origin && (origin->x != target->x || origin->y != target->y)
      ? R_PointToAngle2(origin->x, origin->y, target->x, target->y) >> ANGLETOFINESHIFT
      : fx_random() & FINEMASK;
  viewx=saved_viewx;
  viewy=saved_viewy;
  // One wound per hit, with a loose, asymmetric spread around that point.
  // Use the current cosmetic seed without consuming any of the trajectory draws.
  const unsigned pattern = random_state ^ (random_state >> 13);
  const int spread_bias = (int)((pattern >> 4) & 7) - 3;
  const int lateral = (int)((pattern >> 8) & 15) - 7;
  const unsigned across = (axis + FINEANGLES/4) & FINEMASK;
  const fixed_t entry = origin && kind != BLAST ? target->radius * (4 + (pattern & 3))/9 : 0;
  const fixed_t shift = target->radius/32 * lateral;
  fixed_t wound_x = target->x - FixedMul(entry,finecosine[axis]) + FixedMul(shift,finecosine[across]);
  fixed_t wound_y = target->y - FixedMul(entry,finesine[axis]) + FixedMul(shift,finesine[across]);
  fixed_t wound_z = target->z + target->height/2 + target->height/40 * spread_bias;
  if (R_PointInSubsector(wound_x,wound_y)->sector != target->subsector->sector) {
    wound_x = target->x;
    wound_y = target->y;
  }
  if (trace_contact.target == target) {
    if (R_PointInSubsector(trace_contact.x,trace_contact.y)->sector == target->subsector->sector) {
      wound_x = trace_contact.x;
      wound_y = trace_contact.y;
    }
    wound_z = trace_contact.z;
  } else if (inflictor && (inflictor->flags & MF_MISSILE)) {
    wound_z = inflictor->z + inflictor->height/2;
  }
  if (wound_z < target->z) wound_z = target->z;
  if (wound_z > target->z + target->height) wound_z = target->z + target->height;
  if (kind != HAZARD) impact_mist(wound_x,wound_y,wound_z,axis,kind,gib);
  const int force = damage > 96 ? 6 : damage / 16;
  // Base droplets and launch speed per damage event. Pellets, automatic fire
  // and saw teeth already accumulate through the number of native contacts.
  static const struct { unsigned drops, speed; } spray[] = {
    [BULLET]={16,9}, [PELLET]={9,8}, [MELEE]={19,5}, [BLAST]={36,13},
    [ENERGY]={26,12}, [TELEFRAG]={40,15}, [PROJECTILE]={17,8},
    [SAW]={10,4}, [RAPID]={12,9}, [PLASMA]={8,7}, [HAZARD]={2,2}
  };
  const int count = spray[kind].drops + force + (lethal ? 21 : 0) + (gib ? 31 : 0);
  const int energy = spray[kind].speed;
  for (int i = 0; i < count; ++i) {
    drop_t *drop = &drops[next_drop++ % DROPS];
    // Alternate the stronger side so successive hits do not share a silhouette.
    const int side = ((i % 3 == 0) != ((pattern & 4) != 0)) ? -1 : 1;
    const int fan = side * (FINEMASK / 18 + (int)(fx_random() % (FINEMASK / 9)));
    unsigned direction = (axis + fan + spread_bias * (FINEANGLES / 128)) & FINEMASK;
    if (kind == BLAST || gib || i % 5 == 0) direction = fx_random() & FINEMASK;
    // Each heavy carrier represents a fan of fine spray sharing one wall contact.
    drop->sheet = (heavy && i % 3 != 2) || (power_punch && i % 4 == 0) ||
                 (close_volley && i % 6 == 0);
    // Material at the entry surface blows back and sideways. Start outside
    // the victim's central billboard so a head-on shot is visible on contact.
    if (!drop->sheet && kind != BLAST && (i%3 == 0 || (kind==MELEE && i%2==0)))
      direction = (direction + FINEANGLES / 2) & FINEMASK;
    drop->fragment = gib && i % 13 == 2;
    if (kind == TELEFRAG) direction = fx_random() & FINEMASK;
    else if (drop->sheet && (power_punch || close_volley || i % 3 == 0)) {
      const int spread = kind == ENERGY || power_punch || close_volley ? FINEANGLES/8 : FINEANGLES/4;
      direction = (axis + (int)(fx_random() % (2*spread)) - spread) & FINEMASK;
    }
    const fixed_t speed = ((drop->sheet ? 16 : 3) + fx_random() % (energy+force)) * FRACUNIT;
    const unsigned size_roll = fx_random() & 15;
    // A minority of droplets are heavy enough to leave larger marks.
    if (size_roll < 8) drop->radius = 2;
    else if (size_roll < 14 || (kind == PELLET && !lethal)) drop->radius = 3;
    else drop->radius = 4 + (lethal || kind == BLAST);
    drop->runoff = 0;
    drop->direction = direction;
    const fixed_t spread = (1 + fx_random() % 6) * FRACUNIT;
    drop->x = wound_x + FixedMul(spread,finecosine[direction]);
    drop->y = wound_y + FixedMul(spread,finesine[direction]);
    if (R_PointInSubsector(drop->x,drop->y)->sector != target->subsector->sector) {
      drop->x = wound_x;
      drop->y = wound_y;
    }
    drop->oldx = drop->x;
    drop->oldy = drop->y;
    drop->z = drop->oldz = wound_z + ((int)(fx_random()%15)-7)*FRACUNIT;
    drop->vx = FixedMul(speed, finecosine[direction]);
    drop->vy = FixedMul(speed, finesine[direction]);
    drop->vz = (1 + fx_random() % (kind == BLAST || gib ? 14 : 9))*FRACUNIT;
    if (i % 4 == 0) drop->vz = -drop->vz / 2;
    if (i % 9 == 2 && (kind == BLAST || gib || (lethal && damage >= 32))) {
      drop->vx /= 2;
      drop->vy /= 2;
      drop->vz = (15 + (size_roll & 3))*FRACUNIT;
    }
    drop->life = 64;
    drop->color = i % 6 == 0 ? 2 : fx_random() % 2;
    ++spawned;
  }
}

// Compare in surface coordinates. The clipped corners keep diagonal neighbours
// distinct and the wide differences also work at opposite ends of a map.
static int same_impact(fixed_t x, fixed_t y, fixed_t cx, fixed_t cy,
                       fixed_t rx, fixed_t ry) {
  int64_t dx=(int64_t)x-cx, dy=(int64_t)y-cy;
  if (dx<0) dx=-dx;
  if (dy<0) dy=-dy;
  return dx<rx && dy<ry && dx*ry+dy*rx<(int64_t)rx*ry*3/2;
}

static void prepare_splash_masks(void);
static int splash(int u, int v, unsigned seed);
static int accepts_deposit(int flat);

static int pool_growth(unsigned age) {
  return age < 72 ? 19 + age/3 : 43;
}

// Pool silhouettes use a wider, joined footprint than airborne splashes.
static int pool_shape(int u, int v, unsigned seed) {
  const int lean = (int)((seed >> 8) & 7) - 3;
  const int x = u + v*lean/16 + (v*v-u*u)/190;
  const int y = v + u*v/125;
  const int lobe = ((seed & 1) ? x : -x) - 13;
  const int across = y + (int)((seed >> 4) & 7) - 3;
  const int edge = x*x + y*y;
  const int shoulder = lobe*lobe + across*across;
  if (edge < 19*19 || shoulder < 11*11) return 2;
  return edge < 22*22 || shoulder < 14*14 ? 1 : 0;
}

static int deposit_shape(const stain_t *stain, int u, int v) {
  return stain->pool || stain->runoff ? pool_shape(u,v,stain->pattern) : splash(u,v,stain->pattern);
}

static int wet_pool(const drop_t *drop, const sector_t *sector) {
  for (unsigned n = 0; n < CORPSE_POOLS && n < next_pool; ++n) {
    const unsigned slot = (next_pool - 1 - n) % CORPSE_POOLS;
    const stain_t *pool = &stains[STAINS - CORPSE_POOLS + slot];
    const unsigned age = clock - pool->born;
    if (pool->sector != sector || age >= STAIN_LIFE) continue;

    const fixed_t rx = (int64_t)pool->rx * pool_growth(age) / 43;
    const fixed_t ry = (int64_t)pool->ry * pool_growth(age) / 43;
    const int64_t x = (int64_t)drop->x - pool->x, y = (int64_t)drop->y - pool->y;
    if (!same_impact(drop->x, drop->y, pool->x, pool->y, rx, ry)) continue;
    if (!pool_shape(x * SPLASH_RADIUS / rx, y * SPLASH_RADIUS / ry, pool->pattern)) continue;

    // Repeated impacts at one outlet refresh that spot without evicting
    // other still-wet areas of the same pool.
    wet_patch_t *patch = NULL;
    for (unsigned j=0; j<WET_PATCHES; ++j) {
      wet_patch_t *existing = &pool_wetness[slot].patches[j];
      if (existing->radius && existing->x==x && existing->y==y) {
        patch=existing;
        break;
      }
    }
    if (!patch) patch=&pool_wetness[slot].patches[pool_wetness[slot].next++ % WET_PATCHES];
    *patch = (wet_patch_t){x, y, (3 + drop->radius/2)*FRACUNIT, clock};
    ++pool_wettings;
    return 1;
  }
  return 0;
}

void FS32_BloodForgetCorpse(const mobj_t *corpse) {
  for (unsigned i = 0; i < pending_count; ++i) {
    if (pending_pools[i].corpse != corpse) continue;
    pending_pools[i] = pending_pools[--pending_count];
    return;
  }
}

static void settle_pools(void) {
  for (unsigned i = 0; i < pending_count;) {
    const mobj_t *corpse = pending_pools[i].corpse;
    if (!(corpse->flags & MF_CORPSE) || corpse->health > 0) {
      pending_pools[i] = pending_pools[--pending_count];
      continue;
    }
    if (corpse->z != corpse->floorz || corpse->momx || corpse->momy || corpse->momz) {
      ++i;
      continue;
    }

    const sector_t *sector = corpse->subsector->sector;
    if (corpse->floorz == sector->floorheight && accepts_deposit(sector->floorpic)) {
      const unsigned radius = pending_pools[i].radius;
      const unsigned slot = next_pool++ % CORPSE_POOLS;
      stains[STAINS - CORPSE_POOLS + slot] = (stain_t){
        .x = corpse->x, .y = corpse->y, .sector = sector, .born = clock,
        .rx = (22 + radius)*FRACUNIT, .ry = (17 + radius*4/5)*FRACUNIT,
        .shade = 1, .pattern = fx_random(), .pool = 1
      };
      memset(&pool_wetness[slot], 0, sizeof(pool_wetness[slot]));
      ++landed;
    }
    pending_pools[i] = pending_pools[--pending_count];
  }
}

static void leave_stain(const drop_t *drop, const sector_t *sector) {
  if (drop->runoff == 2) ++ceiling_landings;
  else if (drop->runoff) ++runoff_landed;
  if (wet_pool(drop, sector)) {
    ++landed;
    return;
  }
  if (drop->runoff) {
    // Repeated drips feed one puddle at the foot of this wall.
    for (unsigned i = 0; i < STAINS; ++i) {
      stain_t *stain = &stains[i];
      if (!stain->runoff || stain->sector != sector || clock-stain->born >= STAIN_LIFE) continue;
      if (stain->x != drop->x || stain->y != drop->y) {
        const int64_t dx=(int64_t)drop->x-stain->x, dy=(int64_t)drop->y-stain->y;
        if (dx<=-stain->rx || dx>=stain->rx || dy<=-stain->ry || dy>=stain->ry ||
            deposit_shape(stain,dx*SPLASH_RADIUS/stain->rx,dy*SPLASH_RADIUS/stain->ry)!=2 ||
            R_PointInSubsector(stain->x,stain->y)!=R_PointInSubsector(drop->x,drop->y)) continue;
      }
      const unsigned strength = drop->radius;
      if (stain->rx < (14+3*strength)*FRACUNIT) stain->rx += (strength+1)*FRACUNIT/2;
      if (stain->ry < (11+2*strength)*FRACUNIT) stain->ry += (strength+1)*FRACUNIT/2;
      stain->born=clock;
      ++landed;
      return;
    }
  } else {
    for (unsigned i=0;i<STAINS;++i) {
      stain_t *mark=&stains[i];
      if (mark->sector!=sector || mark->pool || mark->runoff || clock-mark->born>=STAIN_LIFE ||
          !same_impact(drop->x,drop->y,mark->x,mark->y,mark->rx,mark->ry)) continue;
      const unsigned boost = drop->sheet ? 8 : 0;
      if (mark->rx<(16+boost)*FRACUNIT) mark->rx+=(boost ? 2*FRACUNIT : FRACUNIT/2);
      if (mark->ry<(13+boost)*FRACUNIT) mark->ry+=(boost ? FRACUNIT : FRACUNIT/2);
      mark->born=clock;
      ++landed;
      return;
    }
  }
  // Corpses retain a deposit during a volley that displaces ordinary droplets.
  const unsigned slot = next_stain++ % (STAINS - CORPSE_POOLS);
  stain_t *stain = &stains[slot];
  stain->x = drop->x;
  stain->y = drop->y;
  stain->rx = (4 + drop->radius + fx_random() % 7) * FRACUNIT;
  stain->ry = (3 + drop->radius + fx_random() % 6) * FRACUNIT;
  stain->sector = sector;
  stain->born = clock;
  stain->pool = stain->spilled = stain->depth = 0;
  stain->runoff = drop->runoff;
  if (drop->runoff) {
    stain->rx=(6+2*drop->radius)*FRACUNIT;
    stain->ry=(4+2*drop->radius)*FRACUNIT;
  } else if (drop->sheet) {
    stain->rx+=10*FRACUNIT;
    stain->ry+=8*FRACUNIT;
  }
  stain->shade = fx_random() % 3;
  stain->pattern = fx_random();
  if (drop->vx || drop->vy) {
    // Mask i fans toward sector (13*i) mod 32. Its inverse is 5 mod 32.
    // Point the satellite beads downrange when the drop still has momentum.
    const unsigned heading = (drop->direction + FINEANGLES / 64) / (FINEANGLES / 32);
    stain->pattern = (stain->pattern & ~(31u << 20)) | ((heading * 5u & 31u) << 20);
  }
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

static wall_mark_t *new_wall_mark(const side_t *side, const line_t *line) {
  const unsigned slot = next_wall++ % WALL_MARKS;
  wall_mark_t *mark = &wall_marks[slot];
  const uint64_t bit = UINT64_C(1) << slot;
  if (mark->side) wall_by_side[wall_bucket(mark->side)] &= ~bit;
  wall_by_side[wall_bucket(side)] |= bit;
  *mark = (wall_mark_t){.side=side, .line=line, .born=clock, .last_hit=clock};
  return mark;
}

static void leave_wall_mark(const seg_t *seg, const drop_t *drop, double fraction) {
  if (drop->radius < 2 && fx_random() % 3 == 0) return;
  const fixed_t x = drop->x + drop->vx * fraction;
  const fixed_t y = drop->y + drop->vy * fraction;
  const unsigned angle = seg->angle >> ANGLETOFINESHIFT;
  const fixed_t along = seg->offset + FixedMul(x - seg->v1->x, finecosine[angle])
                            + FixedMul(y - seg->v1->y, finesine[angle]);
  const fixed_t z = drop->z + drop->vz * fraction;
  ++wall_landed;
  for (unsigned i=0;i<WALL_MARKS;++i) {
    wall_mark_t *mark=&wall_marks[i];
    if (drop->sheet || mark->stair || mark->line!=seg->linedef || mark->side!=seg->sidedef ||
        clock-mark->last_hit>=STAIN_LIFE ||
        !same_impact(along,z,mark->along,mark->z,mark->rx,mark->ry)) continue;
    if (mark->back && (mark->z>=mark->back->ceilingheight)!=(z>=mark->back->ceilingheight))
      continue;
    mark->last_hit=clock;
    if (mark->supply<8 && drop->radius>=3) ++mark->supply;
    return;
  }
  wall_mark_t *mark = new_wall_mark(seg->sidedef, seg->linedef);
  mark->along = along;
  mark->z = z;
  mark->rx = (3 + 2*drop->radius + fx_random() % 5) * FRACUNIT;
  mark->ry = (4 + 2*drop->radius + fx_random() % 6) * FRACUNIT;
  if (drop->sheet) {
    mark->rx = (30 + (fx_random() % 24))*FRACUNIT;
    mark->ry = (21 + (fx_random() % 19))*FRACUNIT;
  }
  mark->born = mark->last_hit = clock;
  mark->pattern = fx_random();
  mark->bead_length = 0;
  const fixed_t tangent = FixedMul(drop->vx, finecosine[angle]) + FixedMul(drop->vy, finesine[angle]);
  const fixed_t normal = FixedMul(drop->vy, finecosine[angle]) - FixedMul(drop->vx, finesine[angle]);
  mark->directional = abs(tangent) > FRACUNIT && abs(tangent) > abs(normal)/3;
  if (mark->directional) {
    // In mask space a wide mark foreshortens the horizontal velocity.
    // Compensate before choosing the angle so the streak follows its contact.
    mark->rx += mark->rx/2;
    const fixed_t saved_x = viewx, saved_y = viewy;
    const fixed_t horizontal = (int64_t)tangent * mark->ry / mark->rx;
    const unsigned heading = R_PointToAngle2(0, 0, horizontal, -drop->vz);
    viewx = saved_x;
    viewy = saved_y;
    const unsigned variant = ((heading + (1u << 26)) >> 27) * 5u & 31u;
    mark->pattern = (mark->pattern & ~(31u << 20)) | (variant << 20);
    ++glancing_hits;
  }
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

// Join only wet primary runs on the same solid face. Their drawn half-width
// is one mask unit, so narrower or vertically separated runs cannot meet.
static int join_run(wall_mark_t *upper, fixed_t length) {
  if (upper->rx < 9*FRACUNIT) return 0;
  uint64_t slots = wall_by_side[wall_bucket(upper->side)];
  while (slots) {
    wall_mark_t *lower = &wall_marks[__builtin_ctzll(slots)];
    slots &= slots - 1;
    if (lower->side != upper->side || lower->line != upper->line ||
        lower->stair || !lower->supply || lower->bead_length || lower->rx < 9*FRACUNIT ||
        clock - lower->last_hit > 210 || lower->z >= upper->z ||
        (int64_t)upper->z - length > lower->z - (int64_t)lower->ry/4) continue;
    const int64_t dx = (int64_t)upper->drip_x - lower->drip_x;
    const int64_t dy = (int64_t)upper->drip_y - lower->drip_y;
    const fixed_t width = (upper->rx + lower->rx) / SPLASH_RADIUS;
    if (dx < -width || dx > width || dy < -width || dy > width ||
        dx*dx + dy*dy > (int64_t)width*width) continue;
    const fixed_t tip = runoff_length(lower);
    if (tip <= lower->ry/4) continue;
    lower->bead_length = tip;
    lower->next_drip = clock + 5;
    --upper->supply;
    upper->next_drip = clock + 18;
    ++joined_runs;
    return 1;
  }
  return 0;
}

// A floor deposit may feed one downhill face. Test the actual painted core
// at the nearest point of each finite edge, on the current sector geometry.
static void spill_over_edge(stain_t *stain) {
  const sector_t *upper = stain->sector;
  if (!accepts_deposit(upper->floorpic)) return;
  const int growth = stain->pool ? pool_growth(clock-stain->born) : 43;
  const fixed_t rx = (int64_t)stain->rx*growth/43, ry = (int64_t)stain->ry*growth/43;
  for (int n=0; n<upper->linecount; ++n) {
    const line_t *line = upper->lines[n];
    const int side = line->frontsector==upper;
    const sector_t *lower = side ? line->backsector : line->frontsector;
    if (!lower || lower->floorheight >= upper->floorheight ||
        lower->ceilingheight <= upper->floorheight || line->sidenum[side]<0) continue;
    const vertex_t *a = side ? line->v2 : line->v1;
    const vertex_t *b = side ? line->v1 : line->v2;
    const double dx=(double)b->x-a->x, dy=(double)b->y-a->y;
    const double length2=dx*dx+dy*dy;
    if (!length2) continue;
    double t=(((double)stain->x-a->x)*dx+((double)stain->y-a->y)*dy)/length2;
    if (t<0 || t>1) continue;
    fixed_t x=a->x+t*dx, y=a->y+t*dy;
    int64_t ox=(int64_t)x-stain->x, oy=(int64_t)y-stain->y;
    if (ox<=-rx || ox>=rx || oy<=-ry || oy>=ry) continue;
    prepare_splash_masks();
    if (deposit_shape(stain,ox*SPLASH_RADIUS/rx,oy*SPLASH_RADIUS/ry)!=2) continue;
    const double length=__builtin_sqrt(length2);
    const fixed_t nx=dy/length*FRACUNIT, ny=-dx/length*FRACUNIT;
    if (R_PointInSubsector(x+nx,y+ny)->sector!=lower ||
        R_PointInSubsector(x-nx,y-ny)->sector!=upper) continue;
    wall_mark_t *run=new_wall_mark(&sides[line->sidenum[side]],line);
    run->front=lower;
    run->back=upper;
    run->along=t*length;
    run->z=upper->floorheight;
    run->rx=(stain->pool ? 4 : 2)*FRACUNIT;
    run->pattern=stain->pattern;
    run->drip_x=x+nx;
    run->drip_y=y+ny;
    run->stair=stain->depth+1;
    run->supply=1;
    stain->spilled=1;
    ++stair_runs;
    return;
  }
}

static void tick_stairs(void) {
  // Stagger geometry checks while deposits are spreading.
  for (unsigned i=clock%8; i<STAINS; i+=8) {
    stain_t *mark=&stains[i];
    unsigned age=clock-mark->born;
    if (!mark->sector || age<8 || age>(mark->pool ? 79u : 64u) || mark->spilled || mark->depth>=3 ||
        (!mark->pool && !mark->depth && mark->rx<14*FRACUNIT)) continue;
    spill_over_edge(mark);
  }
  for (unsigned i=0; i<WALL_MARKS; ++i) {
    wall_mark_t *run=&wall_marks[i];
    if (!run->stair || !run->supply) continue;
    if (run->back->floorheight!=run->z || run->front->floorheight>=run->z) {
      run->supply=0;
      continue;
    }
    if ((int64_t)(clock-run->born)*2*FRACUNIT < (int64_t)run->z-run->front->floorheight) continue;
    run->supply=0;
    if (!accepts_deposit(run->front->floorpic)) continue;
    stain_t *foot=&stains[next_stain++ % (STAINS-CORPSE_POOLS)];
    *foot=(stain_t){.sector=run->front,.x=run->drip_x,.y=run->drip_y,
      .rx=(23-3*run->stair)*FRACUNIT,.ry=(20-3*run->stair)*FRACUNIT,
      .born=clock,.shade=1,.pattern=run->pattern,.runoff=1,.depth=run->stair};
    ++stair_landings;
    ++landed;
  }
}

static void tick_wall_drips(void) {
  unsigned released=0;
  for (unsigned i=0;i<WALL_MARKS && released<2;++i) {
    wall_mark_t *mark=&wall_marks[runoff_cursor++%WALL_MARKS];
    if (mark->stair || !mark->supply || clock-mark->last_hit>210 || (int32_t)(clock-mark->next_drip)<0)
      continue;
    const fixed_t length=runoff_length(mark);
    if (!length || R_PointInSubsector(mark->drip_x,mark->drip_y)->sector!=mark->front) {
      mark->supply=0;
      continue;
    }
    if (!mark->bead_length && join_run(mark,length)) continue;
    const int heavy = mark->bead_length != 0;
    const unsigned radius = mark->rx >= 32*FRACUNIT ? 5 : heavy ? 4 : 2;
    const fixed_t tip = heavy && mark->bead_length < length ? mark->bead_length : length;
    const fixed_t z = mark->z - tip;
    mark->bead_length = 0;
    drop_t *drop=&drops[next_drop++%DROPS];
    *drop=(drop_t){.x=mark->drip_x, .oldx=mark->drip_x, .y=mark->drip_y,
                   .oldy=mark->drip_y, .z=z, .oldz=z, .vz=-FRACUNIT/2,
                   .life=240, .radius=radius, .color=1, .runoff=1};
    --mark->supply;
    mark->next_drip=clock+15+(clock-mark->last_hit)/5+(mark->pattern%7);
    ++released;
    ++spawned;
    ++runoff_spawned;
  }
}

// These vanilla animated flats represent liquids. Drops vanish into them
// instead of growing a solid decal; sector lighting/damage alone is not
// evidence that a flat is liquid.
static int accepts_deposit(int flat) {
  if (flat==skyflatnum || flat<0 || flat>=numlumps-firstflat) return 0;
  const char *name=lumpinfo[firstflat+flat].name;
  // Limit exclusions to the stock animated liquid frame names. For
  // example SLIME13 is a solid tech flat, despite sharing the prefix.
  static const struct { const char *prefix; int prefix_length, last; } liquids[] = {
    {"NUKAGE",6,3}, {"FWATER",6,4}, {"SWATER",6,4}, {"LAVA",4,4}, {"BLOOD",5,3}
  };
  for (unsigned i=0;i<sizeof(liquids)/sizeof(liquids[0]);++i) {
    const int n=liquids[i].prefix_length;
    if (!strncmp(name,liquids[i].prefix,n) && name[n]>='1' &&
        name[n]<='0'+liquids[i].last && name[n+1]=='\0') return 0;
  }
  if (!strncmp(name,"SLIME",5) && name[7]=='\0') {
    if (name[5]=='0' && name[6]>='1' && name[6]<='9') return 0;
    if (name[5]=='1' && name[6]>='0' && name[6]<='2') return 0;
  }
  return 1;
}

static void strike_ceiling(const drop_t *drop, const sector_t *sector, fixed_t x, fixed_t y) {
  if (!accepts_deposit(sector->ceilingpic) || sector->ceilingheight<=sector->floorheight)
    return;
  unsigned slot;
  for (slot=0;slot<CEILING_MARKS;++slot) {
    stain_t *mark=&ceiling_marks[slot];
    if (mark->sector==sector && clock-mark->born<CEILING_LIFE &&
        same_impact(x,y,mark->x,mark->y,mark->rx,mark->ry)) break;
  }
  if (slot==CEILING_MARKS) {
    slot=next_ceiling++%CEILING_MARKS;
    const fixed_t radius=(4+2*drop->radius)*FRACUNIT;
    ceiling_marks[slot]=(stain_t){.x=x,.y=y,.rx=radius,.ry=radius*3/4,
      .sector=sector,.born=clock,.shade=1,.pattern=fx_random()};
    ceiling_emitters[slot].supply=0;
    ceiling_emitters[slot].next=clock+8+(ceiling_marks[slot].pattern%15);
  } else {
    stain_t *mark=&ceiling_marks[slot];
    if (mark->rx<22*FRACUNIT) mark->rx+=FRACUNIT;
    if (mark->ry<16*FRACUNIT) mark->ry+=FRACUNIT;
    mark->born=clock;
  }
  unsigned supply=ceiling_emitters[slot].supply+1+drop->radius/2;
  ceiling_emitters[slot].supply=supply<8?supply:8;
  ++ceiling_hits;
}

static void tick_ceiling_drips(void) {
  // Service at most one emitter per tic, rotating priority under heavy fire.
  for (unsigned i=0;i<CEILING_MARKS;++i) {
    const unsigned slot=ceiling_cursor++%CEILING_MARKS;
    const stain_t *mark=&ceiling_marks[slot];
    if (!ceiling_emitters[slot].supply || clock-mark->born>210 ||
        (int32_t)(clock-ceiling_emitters[slot].next)<0) continue;
    const sector_t *sector=mark->sector;
    if (!accepts_deposit(sector->ceilingpic) ||
        (int64_t)sector->ceilingheight-sector->floorheight<3*FRACUNIT) {
      ceiling_emitters[slot].supply=0;
      continue;
    }
    const fixed_t z=sector->ceilingheight-2*FRACUNIT;
    drop_t *drop=&drops[next_drop++%DROPS];
    *drop=(drop_t){.x=mark->x,.oldx=mark->x,.y=mark->y,.oldy=mark->y,
      .z=z,.oldz=z,.vz=-FRACUNIT/2,.radius=1,.color=1,.life=240,.runoff=2};
    --ceiling_emitters[slot].supply;
    ceiling_emitters[slot].next=clock+16+(clock-mark->born)/5+mark->pattern%9;
    ++ceiling_drops;
    ++spawned;
    break;
  }
}

void FS32_BloodTick(void) {
  if (!enabled) return;
  settle_pools();
  ++clock;
  if (next_pool || next_stain) tick_stairs();
  if (next_wall) tick_wall_drips();
  if (next_ceiling) tick_ceiling_drips();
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
    const subsector_t *newsub = (nx == drop->x && ny == drop->y) ? oldsub : R_PointInSubsector(nx, ny);
    const sector_t *sector = oldsub->sector;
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
      sector = newsub->sector;
    }
    drop->vx -= drop->vx/18;
    drop->vy -= drop->vy/18;
    drop->z = nz;
    if (mist) drop->vz -= drop->vz / 5;
    else drop->vz -= FRACUNIT * 3 / 4;
    if (drop->z >= sector->ceilingheight) {
      if (sector->ceilingpic==skyflatnum) { drop->life=0; continue; }
      if (!mist && !drop->runoff && nz>drop->oldz && drop->oldz<sector->ceilingheight) {
        const int64_t height=(int64_t)sector->ceilingheight-drop->oldz;
        const int64_t travel=(int64_t)nz-drop->oldz;
        const fixed_t x=drop->oldx+((int64_t)drop->x-drop->oldx)*height/travel;
        const fixed_t y=drop->oldy+((int64_t)drop->y-drop->oldy)*height/travel;
        if (R_PointInSubsector(x,y)->sector==sector) {
          strike_ceiling(drop,sector,x,y);
          drop->life=0;
          continue;
        }
      }
      drop->z = sector->ceilingheight - FRACUNIT;
      drop->vz = -FRACUNIT;
    }
    if (drop->z <= sector->floorheight) {
      if (!mist && (drop->runoff!=2 || accepts_deposit(sector->floorpic)) && (drop->runoff || fx_random() % 3 != 0)) leave_stain(drop, sector);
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

static void prepare_marks(const stain_t *marks, unsigned count, span_bounds_t *bounds,
                          uint64_t *rows, int ceiling) {
  memset(rows,0,sizeof(uint64_t)*SCREENHEIGHT);
  for (unsigned i = 0; i < count; ++i) {
    const stain_t *stain = &marks[i];
    if (!stain->sector || clock-stain->born >= (ceiling?CEILING_LIFE:STAIN_LIFE)) continue;
    const fixed_t plane=ceiling?stain->sector->ceilingheight:stain->sector->floorheight;
    if (ceiling ? (plane<=viewz || !accepts_deposit(stain->sector->ceilingpic)) : plane>=viewz) continue;

    int64_t side, depth;
    project(stain->x, stain->y, &side, &depth);
    const int radius = stain->rx + stain->ry;
    if (depth + radius < 4 * FRACUNIT || depth - radius > DRAW_DISTANCE)
      continue;
    int left = 0, right = viewwidth - 1, first = ceiling ? 0 : centery+1, last = ceiling ? centery-1 : viewheight-1;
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
      int near_y=project_y(plane,depth-radius), far_y=project_y(plane,depth+radius);
      int lo=(ceiling?near_y:far_y)-2, hi=(ceiling?far_y:near_y)+2;
      if (lo>first) first=lo;
      if (hi<last) last=hi;
    }
    bounds[i] = (span_bounds_t){left, right};
    for (int row = first; row <= last; ++row)
      rows[row] |= UINT64_C(1) << i;
  }
}

void FS32_BloodPrepare(void) {
  if (!enabled) return;
  if (!palette_ready) choose_colors();
  if (next_stain || next_pool || next_wall || next_ceiling) prepare_splash_masks();
  prepare_marks(stains,STAINS,bounds,stain_rows,0);
  if (next_ceiling) prepare_marks(ceiling_marks,CEILING_MARKS,ceiling_bounds,ceiling_rows,1);
}

static void ink(int x, int y, byte color) {
  byte *dest = ylookup[y] + columnofs[x << detailshift];
  dest[0] = color;
  if (detailshift) dest[1] = color;
  ++rendered;
}

// Lift the darkest decal shades by a couple of normal COLORMAP steps.
static const lighttable_t *stain_colormap(const lighttable_t *map) {
  if (fixedcolormap) return map;
  const ptrdiff_t row = (map - colormaps) / 256;
  if (row >= NUMCOLORMAPS - 10 && row < NUMCOLORMAPS) return map - 2*256;
  if (row >= NUMCOLORMAPS - 16 && row < NUMCOLORMAPS) return map - 256;
  return map;
}

// Both colors are already lit. Blend in the mounted IWAD's palette and memoize
// the resulting index, preserving surface detail with no true-color scanout.
static void stain_ink(int x, int y, byte pigment, unsigned coverage) {
  if (coverage==16) {
    ink(x,y,pigment);
    return;
  }
  const byte base = ylookup[y][columnofs[x << detailshift]];
  const unsigned key = (coverage << 16) | (pigment << 8) | base;
  const unsigned slot = (key * 0x9e3779b9u) >> (32 - BLEND_CACHE_BITS);
  uint32_t cached = blend_cache[slot];
  if ((cached >> 8) != key) {
    const byte *a = blood_palette + pigment*3, *b = blood_palette + base*3;
    int r = (a[0]*coverage + b[0]*(16-coverage) + 8) / 16;
    int g = (a[1]*coverage + b[1]*(16-coverage) + 8) / 16;
    int blue = (a[2]*coverage + b[2]*(16-coverage) + 8) / 16;
    int closest = 3*256*256;
    unsigned result = pigment;
    for (unsigned i=0;i<256;++i) {
      int dr = r-blood_palette[3*i], dg = g-blood_palette[3*i+1], db = blue-blood_palette[3*i+2];
      int distance = dr*dr+dg*dg+db*db;
      if (distance < closest) {
        result=i;
        closest=distance;
        if (!distance) break;
      }
    }
    blend_cache[slot]=cached=(key<<8)|result;
  }
  ink(x,y,(byte)cached);
}

// Generate connected irregular blotches and a few separate droplets once.
// Each decal samples a stable mask in surface space.
static void prepare_splash_masks(void) {
  if (splash_masks_ready) return;
  for (unsigned i=0;i<SPLASH_VARIANTS;++i) {
    struct { int x, y, radius; } lobe[8]={{0,0,12+(int)(i%4)}};
    unsigned state = 0xa7b6853du ^ (i * 0x9e3779b9u);
    const unsigned angle=(i*13%SPLASH_VARIANTS)*FINEANGLES/SPLASH_VARIANTS;
    const int ax=finecosine[angle], ay=finesine[angle];
    for (unsigned j=1;j<8;++j) {
      state=state*1664525u+1013904223u;
      // Two shoulders draw pigment out from the core. Ahead of them the
      // fan breaks into beads, with one smaller kick on the opposite side.
      const int forward=j<3 ? 4+(int)j*4 : j==7 ? -22 : 19+(int)((state>>12)%10);
      const int across=j<3 ? (j==1 ? -6 : 3) : (int)((state>>21)%27)-13;
      lobe[j].x=(forward*ax-across*ay)/FRACUNIT;
      lobe[j].y=(forward*ay+across*ax)/FRACUNIT;
      lobe[j].radius=j<3 ? 10-(int)j*2 : 2+(int)((state>>8)%4);
    }
    const int lean=(int)(i%7)-3;
    for (int v=-SPLASH_RADIUS;v<=SPLASH_RADIUS;++v) {
      for (int u=-SPLASH_RADIUS;u<=SPLASH_RADIUS;++u) {
        const int x=u+v*lean/8+(v*v-u*u)/170;
        const int y=v+u*(3-(int)(i%5))/9+u*v/150;
        int strength=0;
        for (unsigned j=0;j<8;++j) {
          const int dx=x-lobe[j].x, dy=y-lobe[j].y;
          const int radius=lobe[j].radius;
          const int distance=dx*dx+dy*dy;
          if (distance>=radius*radius) continue;
          strength=1;
          if (distance*4<radius*radius*3) {
            strength=2;
            break;
          }
        }
        const int along=(u*ax+v*ay)/FRACUNIT;
        const int cross=(v*ax-u*ay)/FRACUNIT;
        const int wobble=(along*along/64 + (int)(i%5))%4-2;
        // Narrow radial fingers separate the main splash and satellite beads.
        const int finger=along-7;
        if (finger>=0 && finger<16+(int)(i%6)) {
          const int split=3+finger/3;
          if (abs(cross-split-wobble)<=1 || abs(cross+split+1)<=1)
            strength=strength ? strength : 1;
          if (finger>4 && abs(cross+split/2)<=1) strength=0;
        }
        splash_masks[i][v+SPLASH_RADIUS][u+SPLASH_RADIUS]=strength;
        const int width=along<0 ? 5+along/2 : 6-along/5;
        int sweep=0;
        if (along>=-9 && along<=25 && abs(cross-wobble)<=width)
          sweep=abs(cross-wobble)<width ? 2 : 1;
        // Small separated fingers continue in the direction of travel.
        if ((along>=9 && along<=21 && abs(cross+3+along/5)<=1) ||
            (along>=25 && along<=30 && abs(cross-3)<=1))
          sweep=1;
        sweep_masks[i][v+SPLASH_RADIUS][u+SPLASH_RADIUS]=sweep;
      }
    }
  }
  splash_masks_ready=1;
}

static int splash(int u, int v, unsigned seed) {
  const unsigned mask=(seed>>20)%SPLASH_VARIANTS;
  return splash_masks[mask][v+SPLASH_RADIUS][u+SPLASH_RADIUS];
}

void FS32_BloodFloor(fixed_t worldz, int y, int x1, int x2) {
  if (!enabled || y==centery) return;
  const int ceiling = y<centery;
  if (ceiling && !next_ceiling) return;
  const stain_t *marks=ceiling?ceiling_marks:stains;
  const span_bounds_t *limits=ceiling?ceiling_bounds:bounds;
  const lighttable_t *map = stain_colormap(ds_colormap);
  uint64_t candidates = ceiling?ceiling_rows[y]:stain_rows[y];
  while (candidates) {
    int i = __builtin_ctzll(candidates);
    candidates &= candidates - 1;
    const stain_t *stain = &marks[i];
    if ((ceiling?stain->sector->ceilingheight:stain->sector->floorheight)!=worldz) continue;
    int left = limits[i].left > x1 ? limits[i].left : x1;
    int right = limits[i].right < x2 ? limits[i].right : x2;
    if (left > right) continue;

    int64_t x = (int64_t)ds_xfrac + (int64_t)ds_xstep * (left - x1) - stain->x;
    int64_t y = -(int64_t)ds_yfrac - (int64_t)ds_ystep * (left - x1) - stain->y;
    const unsigned age=clock-stain->born;
    const int growth = stain->pool ? pool_growth(age) : 43;
    const wet_patch_t *patches[WET_PATCHES];
    unsigned wet_count = 0;
    if (stain->pool) {
      const unsigned slot = i - (STAINS - CORPSE_POOLS);
      for (unsigned n = 0; n < WET_PATCHES; ++n) {
        const wet_patch_t *patch = &pool_wetness[slot].patches[n];
        if (patch->radius && clock - patch->born < WET_LIFE) patches[wet_count++] = patch;
      }
    }
    const fixed_t rx=(int64_t)stain->rx*growth/43, ry=(int64_t)stain->ry*growth/43;
    const int shade = 1+(stain->shade==2)+(age>=90);
    for (int column = left; column <= right; ++column, x += ds_xstep, y -= ds_ystep) {
      if (x < -rx || x > rx || y < -ry || y > ry) continue;
      const int u = x * SPLASH_RADIUS / rx, v = y * SPLASH_RADIUS / ry;
      const int shape=deposit_shape(stain,u,v);
      if (shape && R_PointInSubsector(stain->x + x, stain->y + y)->sector == stain->sector) {
        int pigment = shape == 2 ? 2 + (age >= 90) : shade;
        for (unsigned n = 0; n < wet_count; ++n) {
          const wet_patch_t *patch = patches[n];
          const int64_t dx = x - patch->x, dy = y - patch->y;
          if (dx*dx + dy*dy >= (int64_t)patch->radius*patch->radius) continue;
          const int wet = clock - patch->born < 9 ? 1 : 2;
          if (wet < pigment) pigment = wet;
        }
        const unsigned coverage = shape == 2 ? (stain->pool ? 14 : 13) : 9;
        stain_ink(column, ds_y, map[colors[pigment]], coverage);
        if (ceiling) ++ceiling_pixels; else ++floor_pixels;
      }
    }
  }
}

void FS32_BloodWallBegin(const seg_t *seg) {
  wall_count = 0;
  if (!enabled || !next_wall) return;
  uint64_t candidates = wall_by_side[wall_bucket(seg->sidedef)];
  while (candidates) {
    unsigned i = __builtin_ctzll(candidates);
    candidates &= candidates - 1;
    const wall_mark_t *mark = &wall_marks[i];
    if (mark->line == seg->linedef && mark->side == seg->sidedef &&
        clock - mark->last_hit < STAIN_LIFE)
      wall_visible[wall_count++] = mark;
  }
}

void FS32_BloodWall(fixed_t along, fixed_t scale) {
  if (!wall_count) return;
  if (dc_yl > dc_yh) return;
  const lighttable_t *map = stain_colormap(dc_colormap);
  // Accumulate coverage across this wall column, then tint the original
  // texture once. Overlap thickens the coating without burying its detail.
  byte coverage[SCREENHEIGHT];
  byte shade_at[SCREENHEIGHT];
  memset(coverage + dc_yl, 0, dc_yh - dc_yl + 1);
  int top = dc_yh + 1, bottom = dc_yl - 1;
  for (unsigned i = 0; i < wall_count; ++i) {
    const wall_mark_t *mark = wall_visible[i];
    const int64_t dx = (int64_t)along - mark->along;
    if (dx < -mark->rx || dx > mark->rx) continue;
    const int mask_u = (int64_t)dx * SPLASH_RADIUS / mark->rx;
    const int64_t center = centeryfrac - (((int64_t)mark->z - viewz) * scale >> FRACBITS);
    if (mark->stair) {
      if (mark->z!=mark->back->floorheight) continue;
      const int64_t available=(int64_t)mark->z-mark->front->floorheight;
      int64_t length=(int64_t)(clock-mark->born)*2*FRACUNIT;
      if (length>available) length=available;
      // Narrow the stream below its lip and taper the advancing tip.
      for (int y=dc_yl; y<=dc_yh; ++y) {
        const int64_t down=(((int64_t)y*FRACUNIT-center)*FRACUNIT)/scale;
        if (down<0 || down>length) continue;
        const int width=down<2*FRACUNIT ? 26 : 13+(mark->pattern&3);
        if (abs(mask_u)>width || (length-down<FRACUNIT && abs(mask_u)>8)) continue;
        const unsigned strength = abs(mask_u)<8 ? 13 : 9;
        const unsigned shade = 2+(clock-mark->born>=90);
        if (!coverage[y] || shade < shade_at[y]) shade_at[y] = shade;
        const unsigned old = coverage[y] & 15;
        const unsigned strongest = old > strength ? old : strength;
        coverage[y] = strongest | (old ? 16 : 0);
        if (y<top) top=y;
        if (y>bottom) bottom=y;
      }
      continue;
    }
    const fixed_t height = FixedMul(mark->ry, scale);
    if (!height) continue;
    int first = (center - height) >> FRACBITS;
    const int age = clock - mark->born;
    const int drip = age < 45 ? age : 45;
    const int runner = (int)(mark->pattern%11)-5;
    const int offset = mask_u-2*runner;
    const int side_runner = runner<0 ? runner+7 : runner-7;
    const int side_run = (mark->pattern&8) && mask_u==2*side_runner;
    const int long_trail = mark->rx>=9*FRACUNIT && ((mark->rx>32*FRACUNIT ? offset==0 : offset*offset<=1) || side_run);
    fixed_t length = long_trail ? runoff_length(mark) : 0;
    const int bead_column = mark->bead_length && abs(offset) <= 3;
    if (bead_column) {
      length = runoff_length(mark);
      if (length > mark->bead_length) length = mark->bead_length;
    }
    if (side_run) length=(int64_t)length*(9+(mark->pattern&7))/24;
    int64_t end = center+height+(int64_t)height*drip/32;
    const int64_t tip=center+((int64_t)length*scale>>FRACBITS);
    if (tip>end) end=tip;
    int last=end>>FRACBITS;
    if (first < dc_yl) first = dc_yl;
    if (last > dc_yh) last = dc_yh;
    const unsigned dry = clock - mark->last_hit >= 90;
    for (int y = first; y <= last; ++y) {
      const int v = (((int64_t)y * FRACUNIT - center) * 16) / height;
      const int mask_v = (((int64_t)y * FRACUNIT - center) * SPLASH_RADIUS) / height;
      const int shape = mask_v >= -SPLASH_RADIUS && mask_v <= SPLASH_RADIUS
        ? (mark->directional
             ? sweep_masks[(mark->pattern>>20)%SPLASH_VARIANTS][mask_v+SPLASH_RADIUS][mask_u+SPLASH_RADIUS]
             : splash(mask_u,mask_v,mark->pattern)) : 0;
      const int trail = v>3 && (long_trail && (int64_t)y*FRACUNIT<=tip ||
                               v<12+drip/2 && offset*offset<(v<12?5:2));
      const int bead = bead_column && ((int64_t)y*FRACUNIT <= tip) &&
          tip - (int64_t)y*FRACUNIT <= (int64_t)scale*(4-abs(offset));
      if (shape || trail || bead) {
        const int thick=bead || shape==2 || (trail && !side_run && offset*offset<=1);
        const int shade=1+dry+thick;
        const unsigned strength = thick ? 12 : 8;
        if (!coverage[y] || shade < shade_at[y]) shade_at[y] = shade;
        const unsigned old = coverage[y] & 15;
        const unsigned strongest = old > strength ? old : strength;
        coverage[y] = strongest | (old ? 16 : 0);
        if (y<top) top=y;
        if (y>bottom) bottom=y;
      }
    }
  }
  for (int y=top; y<=bottom; ++y) {
    const unsigned sample = coverage[y];
    if (!sample) continue;
    stain_ink(dc_x,y,map[colors[shade_at[y]]],(sample & 15) + (sample >> 4));
    ++wall_pixels;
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
    const fixed_t world_radius = (drop->radius + (mist ? MIST_LIFE-drop->life : 0))*FRACUNIT;
    int radius = FixedMul(scale,world_radius) >> FRACBITS;
    const unsigned seed=slot*2654435761u;
    // Collision radius determines the deposited volume. In flight even the
    // heavier drops read as narrow slivers against a 320-pixel-wide view.
    if (!mist && !drop->fragment) radius=(radius+2)/4;
    const int limit = mist ? 24 : drop->fragment ? 4 : 2;
    if (radius < 1) radius = 1;
    if (radius > limit) radius = limit;
    int tx = 0, ty = 0;
    int64_t os, od;
    if (!mist && project(x-drop->vx/2,y-drop->vy/2,&os,&od)) {
      tx = project_x(os,od)-cx;
      ty = project_y(z-drop->vz/2,od)-cy;
      const int extent=abs(tx)>abs(ty)?abs(tx):abs(ty);
      const int limit=drop->runoff ? 6 : 5+(int)(seed>>29);
      if (extent>limit) {
        tx=tx*limit/extent;
        ty=ty*limit/extent;
      }
    }
    if (!mist && !tx && !ty && radius==2) {
      // A close, head-on trajectory has no measurable screen direction.
      // Use a stable chipped fleck instead of an expanding round billboard.
      tx=(seed&2)?2:-2;
      ty=(seed&4)?1:-1;
    }
    const int left = cx-radius+(tx<0?tx:0), right = cx+radius+(tx>0?tx:0);
    if (right < 0 || left >= viewwidth || cy+radius+(ty>0?ty:0)<0 ||
        cy-radius+(ty<0?ty:0)>=viewheight) continue;
    tails[count] = (tail_t){tx,ty,mist ? drop->life : 0,seed};
    vissprite_t *sprite = &sprites[count];
    sprite->patch = -1-count++;
    sprite->x1 = left < 0 ? 0 : left;
    sprite->x2 = right >= viewwidth ? viewwidth - 1 : right;
    sprite->scale = scale << detailshift;
    sprite->gx = x;
    sprite->gy = y;
    sprite->gz = z - world_radius;
    sprite->gzt = z + world_radius;
    sprite->startfrac = cx;
    sprite->texturemid = cy;
    sprite->xiscale = radius;
    sprite->mobjflags = drop->color | (drop->fragment ? 4 : 0);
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
        const int cross=dy+(tail.seed&1 ? dx/3 : -dx/3);
        const int squared = dx*dx + 2*cross*cross;
        if (squared >= radius*radius) continue;
        unsigned grain = (unsigned)(dx + 20)*0x045d9f3bu ^ (unsigned)(dy+20)*0x119de1f3u ^ tail.seed;
        grain ^= grain >> 16;
        const unsigned density = (sprite->mobjflags == 2 ? 15 : 7) * tail.mist * (radius*radius-squared) / (radius*radius);
        if ((grain&255) < density)
          stain_ink(x,y,sprite->colormap[colors[1+((grain>>8)&1)]],9);
        continue;
      }
      if ((sprite->mobjflags & 4) && abs(dx)+abs(dy)<=radius &&
          abs(dx + (((clock/3+tail.seed)&1) ? dy : -dy))<=radius/2) {
        ink(x,y,sprite->colormap[colors[dy<0 ? 1 : 3]]);
        continue;
      }
      const int along=dx*tail.dx+dy*tail.dy;
      if (along<0 || along>length) continue;
      if (!length && (dx || dy)) continue;
      const int cross=dx*tail.dy-dy*tail.dx;
      const int width=radius==2 && along*2<length ? 18 : 11;
      if (cross*cross*256>length*width*width) continue;
      // A short break near the tail separates a bead from the main filament.
      if ((tail.seed&1) && length>=36 && along*3>length*2 && along*6<length*5) continue;
      const int shade=1+(sprite->mobjflags!=0)+(length && along*3>length*2);
      ink(x, y, sprite->colormap[colors[shade]]);
    }
  }
}
