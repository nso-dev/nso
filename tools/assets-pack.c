/* The packed UI asset blob (build-release/assets.pack, written by nobuild; never scrapable covers), embedded
 * with C23 #embed. assetpack.c reads it back. */
#include <stdalign.h>

alignas(4) const unsigned char nso_asset_pack[] = {
#embed "../build-release/assets.pack"
};
const unsigned long nso_asset_pack_size = sizeof nso_asset_pack;
