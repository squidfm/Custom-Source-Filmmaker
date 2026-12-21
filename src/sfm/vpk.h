//========= Custom Source Filmmaker ============//
//
// Purpose: Lists the files in a VPK without mounting it.
//
//==============================================//
#ifndef SFM_VPK_H
#define SFM_VPK_H

#include <stddef.h>
#include <string>
#include <vector>

namespace sfm
{
// Adds the paths of all files below a folder that have the extension, from the contents of a
// *_dir.vpk (or a VPK in one piece). False if it isn't a VPK; damaged ones give what's readable.
bool ListVpk( const void *pData, size_t nSize, const std::string &folder, const std::string &extension, std::vector<std::string> &files );
}

#endif // SFM_VPK_H
