//========= Custom Source Filmmaker ============//
//
// Purpose: Makes the mesh files (.vtx) of newer models readable for TF2's engine.
//
//          Models compiled with the newer model compiler (MDL version 49, as SFM's and
//          CS:GO's tools make them, and so most of the Workshop) have two more fields in
//          every strip group header of their .vtx: an index count and offset for "topology",
//          eight bytes TF2's engine doesn't know. It steps through the strip groups eight
//          bytes short and reads garbage from the second group on, which crashes it.
//
//==============================================//
#ifndef SFM_VTX_H
#define SFM_VTX_H

#include <stddef.h>
#include <vector>

namespace sfm
{
// The bytes of a .vtx with strip group headers the old size. True when it had the longer ones
// and out holds the result; false when it is fine as it is or isn't a .vtx that can be read.
// bNewerModel: the model's .mdl says version 49 or later, for files that read either way.
bool ConvertVtx( const void *pData, size_t nSize, bool bNewerModel, std::vector<unsigned char> &out );
}

#endif // SFM_VTX_H
