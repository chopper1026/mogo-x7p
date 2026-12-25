"""Compile E4P layout and render functions against the same native host primitives.
Optional. MOGO_E4P_THEME_REFERENCE points at a read-only E4P checkout.
"""
from pathlib import Path


def reference_view(tree, out, root):
    lines = (Path(tree)/'main/apps/app_components.c').read_text().splitlines()
    regions = [(124,143),(156,175),(186,241),(279,366),(539,573),(587,606),
               (613,616),(634,663),(1042,1832)]
    src = '\n'.join('\n'.join(lines[a-1:b]) for a,b in regions)
    for a,b in {
        'uint8_t *fb':'theme_view_t *fb','EpdRect':'mogo_rect_t','.width':'.w','.height':'.h',
        'enum EpdFontFlags':'enum chart_align','EPD_DRAW_ALIGN_':'ALIGN_',
        'app_settings_system_font_size()':'ui_zoom()','app_nav_background_t':'unsigned',
        'ui_tr(':'translate(fb,','measure_pill_w(':'measure_pill_w(fb,',
        'ui_text(fb, 36, 86, 48,':'ui_text_fixed_vc(fb, 36, 114, 50,',
        'ui_nav_status(fb);':'','clamp_pages();':'',
        'app_settings_nav_theme()':'nav_theme_of(fb->s->style)',
        'app_settings_nav_background()':'nav_background_of(fb->s->style)',
        'nav_builtin_name(id)':'nav_bg_name(id,fb->english)',
        'ui_nav_draw_background(fb,':'nav_builtin_preview(fb->p.c,',
        'ui_nav_draw_preview(fb,':'nav_live_preview(fb->p.c,fb->s->style,fb->layer->pixels,',
        'ui_header_bg_draw_preview(fb,':'theme_live_preview(fb->p.c,fb->layer->pixels,',
        's_pending_job':'0','THEME_PENDING_CATALOG':'1','THEME_PENDING_NAV_CATALOG':'2',
        'nav_list_total_packs()':'(1u+fb->layer->catalog.pack_count)',
        'theme_pack_is_solar_grid()':'(fb->pack->rotation==THEME_BG_ROTATION_SOLAR_TERM)',
        's_theme_status.current_term':'theme_bg_term_find_key(fb->current_key)',
    }.items():
        src=src.replace(a,b)
    src=src.replace('static int measure_pill_w(fb,','static int measure_pill_w(theme_view_t *fb,')
    fields={
        'theme_bg_mode()':'layer->choice.mode','find_active_catalog_pack()':'active',
        'theme_job_active()':'busy','s_theme_status.navigation':'s->nav',
        's_cat_view.count':'layer->catalog.pack_count','s_cat_view.packs':'packs',
        's_nav_cat_view.packs':'packs','s_notice':'notice','nav_notice_text()':'notice',
        'theme_list_notice_text()':'notice','s_nav_pack_builtin':'s->builtin',
        's_nav_active_enabled':'enabled','s_nav_active_is_cloud':'cloud',
        's_nav_active_pack_code':'layer->choice.code','s_active_detail.active':'cloud',
        's_active_detail.installed_count':'installed','s_active_detail.total_count':'total',
        's_nav_active_installed':'installed','s_nav_active_total':'total',
    }
    for key in ('notice','current_key','busy_pack','busy'):
        fields['s_theme_status.'+key]=key
    for prefix in ('s_nav_active_', 's_active_detail.'):
        fields[prefix+'item_name']='item_name'
        fields[prefix+'pack_name']='active_name'
    for page in ('nav','theme'):
        for sub in ('pack','list'):
            src=src.replace(f'{page}_{sub}_page_count()', 'theme_pages(fb->s)')
        for k,v in (('pack_page','s->page'),('list_page','s->list'),('clear_confirm','s->confirm'),('pack_code','pack->code')):
            fields[f's_{page}_{k}']=v
    for prefix in ('s_pack_view.', 's_nav_pack_view.'):
        for key in ('code','name','rotation','installed_count','total_count'):
            fields[prefix+key]='pack->'+key
        for k,v in (('active_pack','pack->active'),('active_index','active_index'),
                    ('item_count','s->gallery.count'),('items','s->gallery.items')):
            fields[prefix+k]=v
    for k,v in fields.items():
        src=src.replace(k,'fb->'+v)
    adapter=(root/'src/mogo/app/theme_view.c').read_text()
    prefix=adapter[:adapter.index('static void text(')].replace('#include "theme_layout.h"',
                'enum { COMP_FONT_SCALE_MIN=100, COMP_FONT_SCALE_MAX=130 };')
    dest=Path(out)/'e4p.c'
    dest.write_text(prefix+src+'\n'+adapter[adapter.index('#define T(zh,en)'):])
    return dest

