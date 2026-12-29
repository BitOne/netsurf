/**
 * \file
 * Which parts of HarfBuzz the browser uses.
 *
 * The build gives HB_TINY, which leaves out nearly all that is optional. This
 * file takes back what pages need: variable fonts, the old kern table, marks
 * and Arabic letters for fonts without tables, features that depend on the
 * script, and lists of the glyphs that lookups use.
 */
#undef HB_NO_VAR
#undef HB_NO_LEGACY
#undef HB_NO_LAYOUT_COLLECT_GLYPHS
#undef HB_OPTIMIZE_SIZE_MORE
#undef HB_NO_UCD_UNASSIGNED
#define HB_NO_CFF
#define HB_NO_FALLBACK_SHAPE
#define HB_NO_CMAP_LEGACY_SUBTABLES
#define HB_NO_OT_SHAPER_HEBREW_FALLBACK
#define HB_NO_VAR_COMPOSITES
