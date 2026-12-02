#ifndef PORT_SYSTEM_L10N_H
#define PORT_SYSTEM_L10N_H

/*
 * The interface's string marks (ui/l10n.h has their rules), here below the
 * menu so that port C under it marks its own messages without the menu's
 * header (gpu/hires.c, gpu/portrait_pack.c): the menu shows them through
 * tr(). They translate nothing themselves; tools/l10n.py extracts them from
 * every folder one of whose sources includes an l10n.h, this one too.
 */

/* A string marked for extraction where it is not translated at once. */
#define N_(s) s

/* A word in one of its senses: "context\004word" (ui/l10n.h NC_). */
#define L10N_CONTEXT_END "\004"
#define NC_(context, s) context L10N_CONTEXT_END s

#endif /* PORT_SYSTEM_L10N_H */
