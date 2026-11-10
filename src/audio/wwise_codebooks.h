#pragma once

/* The codebooks Wwise Vorbis setups refer to by number (aoTuV 6.03 set), in
   Wwise's packed form. C, as the tables are vgmstream's. */

#ifdef __cplusplus
extern "C" {
#endif

/* The codebook with that number, or null; `size` gets its bytes. */
const unsigned char* wavequench_wwise_codebook(unsigned id, unsigned* size);
/* Numbers go from 0 to the count, minus one. */
unsigned wavequench_wwise_codebook_count(void);

#ifdef __cplusplus
}
#endif
