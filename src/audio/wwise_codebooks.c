/* The codebooks of Wwise Vorbis (aoTuV 6.03 set), from vgmstream's tables. */

#include "coding/libs/vorbis_codebooks_wwise.h"

#include "audio/wwise_codebooks.h"

const unsigned char* wavequench_wwise_codebook(unsigned id, unsigned* size) {
    for (int i = 0; i < vcb_list_count_aotuv603; ++i) {
        if (vcb_list_aotuv603[i].id == id) {
            *size = vcb_list_aotuv603[i].size;
            return vcb_list_aotuv603[i].codebooks;
        }
    }
    *size = 0;
    return 0;
}

unsigned wavequench_wwise_codebook_count(void) {
    return (unsigned)vcb_list_count_aotuv603;
}
