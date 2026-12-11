/* SPDX-License-Identifier: MPL-2.0 */
/* docs/PARAMS.md from the registry: cc -std=gnu99 -Ihost -Iapp -Iapp/dsp -Ibuild/host/gen -o build/param_table host/param_table.c
 * app/dsp/fractal.c app/dsp/music.c app/dsp/synth.c -lm && build/param_table > docs/PARAMS.md (after host/run.sh has made build/host/gen) */
#include <stdio.h>
#include <stdint.h>
#include "plat.h"
#include "params.c"
uint32_t plat_ticks24(void) { return 0; }   /* (synth.c's clock, never run here) */
static const char *SC[] = {"preset", "global", "window", "virtual", "matrix row"};
int main(void)
{
    int i;
    printf("| ID | Name | Page | Range | Default | Kept in | Values |\n| --- | --- | --- | --- | --- | --- | --- |\n");
    for (i = 0; i < NPARAM; i++) {
        const param_t *r = &REG[i];
        char vals[200] = "";
        if (r->list) {
            int k, n = 0;
            for (k = 0; k <= r->hi - r->lo && n < 180; k++)
                n += snprintf(vals + n, sizeof vals - n, "%s%s", k ? ", " : "", r->list[k]);
        }
        printf("| %d | %s | %s | %d..%d | %d | %s | %s |\n", r->id, r->name ? r->name : "", r->page ? r->page : "",
               r->lo, r->hi, r->def, r->scope < 5 ? SC[r->scope] : "?", vals);
    }
    return 0;
}
