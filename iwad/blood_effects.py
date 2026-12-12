"""Wire the optional FS32 impact effects into wasmdoom v0.0.2."""

from pathlib import Path
import shutil


def patch_blood(root, change):
    src = root / 'src'
    local = Path(__file__).parent
    for name in ('c', 'h'):
        shutil.copyfile(local / f'fs32-blood.{name}', src / f'fs32_blood.{name}')
    change(root / 'build.zig', '    "src/p_inter.c",',
           '    "src/p_inter.c",\n    "src/fs32_blood.c",')
    for filename, hook, patched in (
        ('p_pspr.c', '    P_DamageMobj(linetarget, mo->target, mo->target, damage);',
         '    FS32_SpecialDamage(linetarget, mo->target, damage, 0);'),
        ('p_map.c', '  P_DamageMobj(thing, tmthing, tmthing, 10000);',
         '  FS32_SpecialDamage(thing, tmthing, 10000, 1);'),
        ('p_inter.c', '  // do the damage\n  target->health -= damage;',
         '  // do the damage\n  FS32_BloodDamage(target, inflictor, source, damage);\n  target->health -= damage;'),
        ('p_mobj.c', 'void P_RemoveMobj(mobj_t *mobj) {',
         'void P_RemoveMobj(mobj_t *mobj) {\n  FS32_BloodForgetCorpse(mobj);'),
        ('p_setup.c', '  totalkills = totalitems = totalsecret = wminfo.maxfrags = 0;',
         '  FS32_BloodReset();\n  totalkills = totalitems = totalsecret = wminfo.maxfrags = 0;'),
        ('p_tick.c', '  P_RespawnSpecials();',
         '  P_RespawnSpecials();\n  FS32_BloodTick();'),
        ('r_plane.c', 'fixed_t planeheight;', 'fixed_t planeheight;\nstatic fixed_t fs32_plane_z;'),
        ('r_things.c', 'vissprite_t vissprites[MAXVISSPRITES];',
         'vissprite_t vissprites[MAXVISSPRITES + FS32_BLOOD_VISIBLE];'),
    ):
        path = src / filename
        path.write_text('#include "fs32_blood.h"\n' + path.read_text(encoding='utf-8'),
                        encoding='utf-8', newline='\n')
        change(path, hook, patched)
    change(src / 'p_map.c', '    P_DamageMobj(th, shootthing, shootthing, la_damage);',
           '    FS32_TraceDamage(th, shootthing, la_damage, x, y, z);')
    change(src / 'r_plane.c', '  spanfunc();', '  spanfunc();\n  FS32_BloodFloor(fs32_plane_z, y, x1, x2);')
    change(src / 'r_plane.c', '    planeheight = abs(pl->height - viewz);',
           '    fs32_plane_z = pl->height;\n    planeheight = abs(pl->height - viewz);')
    renderer = src / 'r_main.c'
    renderer.write_text('#include "fs32_blood.h"\n' + renderer.read_text(encoding='utf-8'),
                        encoding='utf-8', newline='\n')
    change(renderer, '  R_SetupFrame(player);', '  R_SetupFrame(player);\n  FS32_BloodPrepare();')
    change(src / 'r_things.c', '  R_DrawVisSprite(spr, spr->x1, spr->x2);',
           '  if (spr->patch < 0)\n    FS32_BloodDraw(spr);\n  else\n    R_DrawVisSprite(spr, spr->x1, spr->x2);')
    change(src / 'r_things.c', '  R_SortVisSprites();',
           '  vissprite_p += FS32_BloodSprites(vissprite_p);\n  R_SortVisSprites();')
    change(src / 'r_things.h', 'extern vissprite_t vissprites[MAXVISSPRITES];',
           'extern vissprite_t vissprites[];')

    walls = src / 'r_segs.c'
    walls.write_text('#include "fs32_blood.h"\n' + walls.read_text(encoding='utf-8'),
                     encoding='utf-8', newline='\n')
    change(walls, '  for (; rw_x < rw_stopx; rw_x++) {',
           '  FS32_BloodWallBegin(curline);\n  for (; rw_x < rw_stopx; rw_x++) {')
    change(walls, '  fixed_t texturecolumn;\n  int top;',
           '  fixed_t texturecolumn, wall_along = 0;\n  int top;')
    change(walls, '      texturecolumn >>= FRACBITS;',
           '      wall_along = texturecolumn - sidedef->textureoffset;\n      texturecolumn >>= FRACBITS;')
    for indentation, next_statement in (
        ('      ', 'ceilingclip[rw_x] = viewheight;'),
        ('          ', 'ceilingclip[rw_x] = mid;'),
        ('          ', 'floorclip[rw_x] = mid;'),
    ):
        draw = f'{indentation}colfunc();\n'
        following = f'{indentation}{next_statement}'
        change(walls, draw + following,
               draw + f'{indentation}FS32_BloodWall(wall_along, rw_scale);\n' + following)
