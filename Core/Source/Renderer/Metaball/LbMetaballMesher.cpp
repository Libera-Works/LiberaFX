#include "../../Math/LbFloat4.h"
#include "LbMetaballShape.h"
#include "liberafx/engine/Renderer/LbMetaballMesher.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <type_traits>

namespace liberafx::metaball {
namespace metaball_mesher_detail {

constexpr int kEdgeTable[256] = {
    0x0, 0x109, 0x203, 0x30a, 0x406, 0x50f, 0x605, 0x70c,
    0x80c, 0x905, 0xa0f, 0xb06, 0xc0a, 0xd03, 0xe09, 0xf00,
    0x190, 0x99, 0x393, 0x29a, 0x596, 0x49f, 0x795, 0x69c,
    0x99c, 0x895, 0xb9f, 0xa96, 0xd9a, 0xc93, 0xf99, 0xe90,
    0x230, 0x339, 0x33, 0x13a, 0x636, 0x73f, 0x435, 0x53c,
    0xa3c, 0xb35, 0x83f, 0x936, 0xe3a, 0xf33, 0xc39, 0xd30,
    0x3a0, 0x2a9, 0x1a3, 0xaa, 0x7a6, 0x6af, 0x5a5, 0x4ac,
    0xbac, 0xaa5, 0x9af, 0x8a6, 0xfaa, 0xea3, 0xda9, 0xca0,
    0x460, 0x569, 0x663, 0x76a, 0x66, 0x16f, 0x265, 0x36c,
    0xc6c, 0xd65, 0xe6f, 0xf66, 0x86a, 0x963, 0xa69, 0xb60,
    0x5f0, 0x4f9, 0x7f3, 0x6fa, 0x1f6, 0xff, 0x3f5, 0x2fc,
    0xdfc, 0xcf5, 0xfff, 0xef6, 0x9fa, 0x8f3, 0xbf9, 0xaf0,
    0x650, 0x759, 0x453, 0x55a, 0x256, 0x35f, 0x55, 0x15c,
    0xe5c, 0xf55, 0xc5f, 0xd56, 0xa5a, 0xb53, 0x859, 0x950,
    0x7c0, 0x6c9, 0x5c3, 0x4ca, 0x3c6, 0x2cf, 0x1c5, 0xcc,
    0xfcc, 0xec5, 0xdcf, 0xcc6, 0xbca, 0xac3, 0x9c9, 0x8c0,
    0x8c0, 0x9c9, 0xac3, 0xbca, 0xcc6, 0xdcf, 0xec5, 0xfcc,
    0xcc, 0x1c5, 0x2cf, 0x3c6, 0x4ca, 0x5c3, 0x6c9, 0x7c0,
    0x950, 0x859, 0xb53, 0xa5a, 0xd56, 0xc5f, 0xf55, 0xe5c,
    0x15c, 0x55, 0x35f, 0x256, 0x55a, 0x453, 0x759, 0x650,
    0xaf0, 0xbf9, 0x8f3, 0x9fa, 0xef6, 0xfff, 0xcf5, 0xdfc,
    0x2fc, 0x3f5, 0xff, 0x1f6, 0x6fa, 0x7f3, 0x4f9, 0x5f0,
    0xb60, 0xa69, 0x963, 0x86a, 0xf66, 0xe6f, 0xd65, 0xc6c,
    0x36c, 0x265, 0x16f, 0x66, 0x76a, 0x663, 0x569, 0x460,
    0xca0, 0xda9, 0xea3, 0xfaa, 0x8a6, 0x9af, 0xaa5, 0xbac,
    0x4ac, 0x5a5, 0x6af, 0x7a6, 0xaa, 0x1a3, 0x2a9, 0x3a0,
    0xd30, 0xc39, 0xf33, 0xe3a, 0x936, 0x83f, 0xb35, 0xa3c,
    0x53c, 0x435, 0x73f, 0x636, 0x13a, 0x33, 0x339, 0x230,
    0xe90, 0xf99, 0xc93, 0xd9a, 0xa96, 0xb9f, 0x895, 0x99c,
    0x69c, 0x795, 0x49f, 0x596, 0x29a, 0x393, 0x99, 0x190,
    0xf00, 0xe09, 0xd03, 0xc0a, 0xb06, 0xa0f, 0x905, 0x80c,
    0x70c, 0x605, 0x50f, 0x406, 0x30a, 0x203, 0x109, 0x0
};

constexpr int kTriTable[256][16] = {
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 8, 3, 9, 8, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 1, 2, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 2, 10, 0, 2, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 8, 3, 2, 10, 8, 10, 9, 8, -1, -1, -1, -1, -1, -1, -1},
    {3, 11, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 11, 2, 8, 11, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 11, 2, 1, 9, 11, 9, 8, 11, -1, -1, -1, -1, -1, -1, -1},
    {3, 10, 1, 11, 10, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 10, 1, 0, 8, 10, 8, 11, 10, -1, -1, -1, -1, -1, -1, -1},
    {3, 9, 0, 3, 11, 9, 11, 10, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 8, 10, 10, 8, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 3, 0, 7, 3, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 1, 9, 4, 7, 1, 7, 3, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 4, 7, 3, 0, 4, 1, 2, 10, -1, -1, -1, -1, -1, -1, -1},
    {9, 2, 10, 9, 0, 2, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1},
    {2, 10, 9, 2, 9, 7, 2, 7, 3, 7, 9, 4, -1, -1, -1, -1},
    {8, 4, 7, 3, 11, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 4, 7, 11, 2, 4, 2, 0, 4, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 1, 8, 4, 7, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1},
    {4, 7, 11, 9, 4, 11, 9, 11, 2, 9, 2, 1, -1, -1, -1, -1},
    {3, 10, 1, 3, 11, 10, 7, 8, 4, -1, -1, -1, -1, -1, -1, -1},
    {1, 11, 10, 1, 4, 11, 1, 0, 4, 7, 11, 4, -1, -1, -1, -1},
    {4, 7, 8, 9, 0, 11, 9, 11, 10, 11, 0, 3, -1, -1, -1, -1},
    {4, 7, 11, 4, 11, 9, 9, 11, 10, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, 0, 8, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 5, 4, 1, 5, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 5, 4, 8, 3, 5, 3, 1, 5, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 9, 5, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 1, 2, 10, 4, 9, 5, -1, -1, -1, -1, -1, -1, -1},
    {5, 2, 10, 5, 4, 2, 4, 0, 2, -1, -1, -1, -1, -1, -1, -1},
    {2, 10, 5, 3, 2, 5, 3, 5, 4, 3, 4, 8, -1, -1, -1, -1},
    {9, 5, 4, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 11, 2, 0, 8, 11, 4, 9, 5, -1, -1, -1, -1, -1, -1, -1},
    {0, 5, 4, 0, 1, 5, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1},
    {2, 1, 5, 2, 5, 8, 2, 8, 11, 4, 8, 5, -1, -1, -1, -1},
    {10, 3, 11, 10, 1, 3, 9, 5, 4, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 5, 0, 8, 1, 8, 10, 1, 8, 11, 10, -1, -1, -1, -1},
    {5, 4, 0, 5, 0, 11, 5, 11, 10, 11, 0, 3, -1, -1, -1, -1},
    {5, 4, 8, 5, 8, 10, 10, 8, 11, -1, -1, -1, -1, -1, -1, -1},
    {9, 7, 8, 5, 7, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 3, 0, 9, 5, 3, 5, 7, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 7, 8, 0, 1, 7, 1, 5, 7, -1, -1, -1, -1, -1, -1, -1},
    {1, 5, 3, 3, 5, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 7, 8, 9, 5, 7, 10, 1, 2, -1, -1, -1, -1, -1, -1, -1},
    {10, 1, 2, 9, 5, 0, 5, 3, 0, 5, 7, 3, -1, -1, -1, -1},
    {8, 0, 2, 8, 2, 5, 8, 5, 7, 10, 5, 2, -1, -1, -1, -1},
    {2, 10, 5, 2, 5, 3, 3, 5, 7, -1, -1, -1, -1, -1, -1, -1},
    {7, 9, 5, 7, 8, 9, 3, 11, 2, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 7, 9, 7, 2, 9, 2, 0, 2, 7, 11, -1, -1, -1, -1},
    {2, 3, 11, 0, 1, 8, 1, 7, 8, 1, 5, 7, -1, -1, -1, -1},
    {11, 2, 1, 11, 1, 7, 7, 1, 5, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 8, 8, 5, 7, 10, 1, 3, 10, 3, 11, -1, -1, -1, -1},
    {5, 7, 0, 5, 0, 9, 7, 11, 0, 1, 0, 10, 11, 10, 0, -1},
    {11, 10, 0, 11, 0, 3, 10, 5, 0, 8, 0, 7, 5, 7, 0, -1},
    {11, 10, 5, 7, 11, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {10, 6, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 1, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 8, 3, 1, 9, 8, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 5, 2, 6, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 5, 1, 2, 6, 3, 0, 8, -1, -1, -1, -1, -1, -1, -1},
    {9, 6, 5, 9, 0, 6, 0, 2, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 9, 8, 5, 8, 2, 5, 2, 6, 3, 2, 8, -1, -1, -1, -1},
    {2, 3, 11, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 0, 8, 11, 2, 0, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 2, 3, 11, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 1, 9, 2, 9, 11, 2, 9, 8, 11, -1, -1, -1, -1},
    {6, 3, 11, 6, 5, 3, 5, 1, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 11, 0, 11, 5, 0, 5, 1, 5, 11, 6, -1, -1, -1, -1},
    {3, 11, 6, 0, 3, 6, 0, 6, 5, 0, 5, 9, -1, -1, -1, -1},
    {6, 5, 9, 6, 9, 11, 11, 9, 8, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 4, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 3, 0, 4, 7, 3, 6, 5, 10, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 5, 10, 6, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1},
    {10, 6, 5, 1, 9, 7, 1, 7, 3, 7, 9, 4, -1, -1, -1, -1},
    {6, 1, 2, 6, 5, 1, 4, 7, 8, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 5, 5, 2, 6, 3, 0, 4, 3, 4, 7, -1, -1, -1, -1},
    {8, 4, 7, 9, 0, 5, 0, 6, 5, 0, 2, 6, -1, -1, -1, -1},
    {7, 3, 9, 7, 9, 4, 3, 2, 9, 5, 9, 6, 2, 6, 9, -1},
    {3, 11, 2, 7, 8, 4, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 4, 7, 2, 4, 2, 0, 2, 7, 11, -1, -1, -1, -1},
    {0, 1, 9, 4, 7, 8, 2, 3, 11, 5, 10, 6, -1, -1, -1, -1},
    {9, 2, 1, 9, 11, 2, 9, 4, 11, 7, 11, 4, 5, 10, 6, -1},
    {8, 4, 7, 3, 11, 5, 3, 5, 1, 5, 11, 6, -1, -1, -1, -1},
    {5, 1, 11, 5, 11, 6, 1, 0, 11, 7, 11, 4, 0, 4, 11, -1},
    {0, 5, 9, 0, 6, 5, 0, 3, 6, 11, 6, 3, 8, 4, 7, -1},
    {6, 5, 9, 6, 9, 11, 4, 7, 9, 7, 11, 9, -1, -1, -1, -1},
    {10, 4, 9, 6, 4, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 10, 6, 4, 9, 10, 0, 8, 3, -1, -1, -1, -1, -1, -1, -1},
    {10, 0, 1, 10, 6, 0, 6, 4, 0, -1, -1, -1, -1, -1, -1, -1},
    {8, 3, 1, 8, 1, 6, 8, 6, 4, 6, 1, 10, -1, -1, -1, -1},
    {1, 4, 9, 1, 2, 4, 2, 6, 4, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 1, 2, 9, 2, 4, 9, 2, 6, 4, -1, -1, -1, -1},
    {0, 2, 4, 4, 2, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 3, 2, 8, 2, 4, 4, 2, 6, -1, -1, -1, -1, -1, -1, -1},
    {10, 4, 9, 10, 6, 4, 11, 2, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 2, 2, 8, 11, 4, 9, 10, 4, 10, 6, -1, -1, -1, -1},
    {3, 11, 2, 0, 1, 6, 0, 6, 4, 6, 1, 10, -1, -1, -1, -1},
    {6, 4, 1, 6, 1, 10, 4, 8, 1, 2, 1, 11, 8, 11, 1, -1},
    {9, 6, 4, 9, 3, 6, 9, 1, 3, 11, 6, 3, -1, -1, -1, -1},
    {8, 11, 1, 8, 1, 0, 11, 6, 1, 9, 1, 4, 6, 4, 1, -1},
    {3, 11, 6, 3, 6, 0, 0, 6, 4, -1, -1, -1, -1, -1, -1, -1},
    {6, 4, 8, 11, 6, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 10, 6, 7, 8, 10, 8, 9, 10, -1, -1, -1, -1, -1, -1, -1},
    {0, 7, 3, 0, 10, 7, 0, 9, 10, 6, 7, 10, -1, -1, -1, -1},
    {10, 6, 7, 1, 10, 7, 1, 7, 8, 1, 8, 0, -1, -1, -1, -1},
    {10, 6, 7, 10, 7, 1, 1, 7, 3, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 6, 1, 6, 8, 1, 8, 9, 8, 6, 7, -1, -1, -1, -1},
    {2, 6, 9, 2, 9, 1, 6, 7, 9, 0, 9, 3, 7, 3, 9, -1},
    {7, 8, 0, 7, 0, 6, 6, 0, 2, -1, -1, -1, -1, -1, -1, -1},
    {7, 3, 2, 6, 7, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 11, 10, 6, 8, 10, 8, 9, 8, 6, 7, -1, -1, -1, -1},
    {2, 0, 7, 2, 7, 11, 0, 9, 7, 6, 7, 10, 9, 10, 7, -1},
    {1, 8, 0, 1, 7, 8, 1, 10, 7, 6, 7, 10, 2, 3, 11, -1},
    {11, 2, 1, 11, 1, 7, 10, 6, 1, 6, 7, 1, -1, -1, -1, -1},
    {8, 9, 6, 8, 6, 7, 9, 1, 6, 11, 6, 3, 1, 3, 6, -1},
    {0, 9, 1, 11, 6, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 8, 0, 7, 0, 6, 3, 11, 0, 11, 6, 0, -1, -1, -1, -1},
    {7, 11, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 6, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 1, 9, 8, 3, 1, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1},
    {10, 1, 2, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 3, 0, 8, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1},
    {2, 9, 0, 2, 10, 9, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1},
    {6, 11, 7, 2, 10, 3, 10, 8, 3, 10, 9, 8, -1, -1, -1, -1},
    {7, 2, 3, 6, 2, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 0, 8, 7, 6, 0, 6, 2, 0, -1, -1, -1, -1, -1, -1, -1},
    {2, 7, 6, 2, 3, 7, 0, 1, 9, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 2, 1, 8, 6, 1, 9, 8, 8, 7, 6, -1, -1, -1, -1},
    {10, 7, 6, 10, 1, 7, 1, 3, 7, -1, -1, -1, -1, -1, -1, -1},
    {10, 7, 6, 1, 7, 10, 1, 8, 7, 1, 0, 8, -1, -1, -1, -1},
    {0, 3, 7, 0, 7, 10, 0, 10, 9, 6, 10, 7, -1, -1, -1, -1},
    {7, 6, 10, 7, 10, 8, 8, 10, 9, -1, -1, -1, -1, -1, -1, -1},
    {6, 8, 4, 11, 8, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 6, 11, 3, 0, 6, 0, 4, 6, -1, -1, -1, -1, -1, -1, -1},
    {8, 6, 11, 8, 4, 6, 9, 0, 1, -1, -1, -1, -1, -1, -1, -1},
    {9, 4, 6, 9, 6, 3, 9, 3, 1, 11, 3, 6, -1, -1, -1, -1},
    {6, 8, 4, 6, 11, 8, 2, 10, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 3, 0, 11, 0, 6, 11, 0, 4, 6, -1, -1, -1, -1},
    {4, 11, 8, 4, 6, 11, 0, 2, 9, 2, 10, 9, -1, -1, -1, -1},
    {10, 9, 3, 10, 3, 2, 9, 4, 3, 11, 3, 6, 4, 6, 3, -1},
    {8, 2, 3, 8, 4, 2, 4, 6, 2, -1, -1, -1, -1, -1, -1, -1},
    {0, 4, 2, 4, 6, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 2, 3, 4, 2, 4, 6, 4, 3, 8, -1, -1, -1, -1},
    {1, 9, 4, 1, 4, 2, 2, 4, 6, -1, -1, -1, -1, -1, -1, -1},
    {8, 1, 3, 8, 6, 1, 8, 4, 6, 6, 10, 1, -1, -1, -1, -1},
    {10, 1, 0, 10, 0, 6, 6, 0, 4, -1, -1, -1, -1, -1, -1, -1},
    {4, 6, 3, 4, 3, 8, 6, 10, 3, 0, 3, 9, 10, 9, 3, -1},
    {10, 9, 4, 6, 10, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 5, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 4, 9, 5, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 0, 1, 5, 4, 0, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1},
    {11, 7, 6, 8, 3, 4, 3, 5, 4, 3, 1, 5, -1, -1, -1, -1},
    {9, 5, 4, 10, 1, 2, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1},
    {6, 11, 7, 1, 2, 10, 0, 8, 3, 4, 9, 5, -1, -1, -1, -1},
    {7, 6, 11, 5, 4, 10, 4, 2, 10, 4, 0, 2, -1, -1, -1, -1},
    {3, 4, 8, 3, 5, 4, 3, 2, 5, 10, 5, 2, 11, 7, 6, -1},
    {7, 2, 3, 7, 6, 2, 5, 4, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, 0, 8, 6, 0, 6, 2, 6, 8, 7, -1, -1, -1, -1},
    {3, 6, 2, 3, 7, 6, 1, 5, 0, 5, 4, 0, -1, -1, -1, -1},
    {6, 2, 8, 6, 8, 7, 2, 1, 8, 4, 8, 5, 1, 5, 8, -1},
    {9, 5, 4, 10, 1, 6, 1, 7, 6, 1, 3, 7, -1, -1, -1, -1},
    {1, 6, 10, 1, 7, 6, 1, 0, 7, 8, 7, 0, 9, 5, 4, -1},
    {4, 0, 10, 4, 10, 5, 0, 3, 10, 6, 10, 7, 3, 7, 10, -1},
    {7, 6, 10, 7, 10, 8, 5, 4, 10, 4, 8, 10, -1, -1, -1, -1},
    {6, 9, 5, 6, 11, 9, 11, 8, 9, -1, -1, -1, -1, -1, -1, -1},
    {3, 6, 11, 0, 6, 3, 0, 5, 6, 0, 9, 5, -1, -1, -1, -1},
    {0, 11, 8, 0, 5, 11, 0, 1, 5, 5, 6, 11, -1, -1, -1, -1},
    {6, 11, 3, 6, 3, 5, 5, 3, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 9, 5, 11, 9, 11, 8, 11, 5, 6, -1, -1, -1, -1},
    {0, 11, 3, 0, 6, 11, 0, 9, 6, 5, 6, 9, 1, 2, 10, -1},
    {11, 8, 5, 11, 5, 6, 8, 0, 5, 10, 5, 2, 0, 2, 5, -1},
    {6, 11, 3, 6, 3, 5, 2, 10, 3, 10, 5, 3, -1, -1, -1, -1},
    {5, 8, 9, 5, 2, 8, 5, 6, 2, 3, 8, 2, -1, -1, -1, -1},
    {9, 5, 6, 9, 6, 0, 0, 6, 2, -1, -1, -1, -1, -1, -1, -1},
    {1, 5, 8, 1, 8, 0, 5, 6, 8, 3, 8, 2, 6, 2, 8, -1},
    {1, 5, 6, 2, 1, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 3, 6, 1, 6, 10, 3, 8, 6, 5, 6, 9, 8, 9, 6, -1},
    {10, 1, 0, 10, 0, 6, 9, 5, 0, 5, 6, 0, -1, -1, -1, -1},
    {0, 3, 8, 5, 6, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {10, 5, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 5, 10, 7, 5, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 5, 10, 11, 7, 5, 8, 3, 0, -1, -1, -1, -1, -1, -1, -1},
    {5, 11, 7, 5, 10, 11, 1, 9, 0, -1, -1, -1, -1, -1, -1, -1},
    {10, 7, 5, 10, 11, 7, 9, 8, 1, 8, 3, 1, -1, -1, -1, -1},
    {11, 1, 2, 11, 7, 1, 7, 5, 1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 1, 2, 7, 1, 7, 5, 7, 2, 11, -1, -1, -1, -1},
    {9, 7, 5, 9, 2, 7, 9, 0, 2, 2, 11, 7, -1, -1, -1, -1},
    {7, 5, 2, 7, 2, 11, 5, 9, 2, 3, 2, 8, 9, 8, 2, -1},
    {2, 5, 10, 2, 3, 5, 3, 7, 5, -1, -1, -1, -1, -1, -1, -1},
    {8, 2, 0, 8, 5, 2, 8, 7, 5, 10, 2, 5, -1, -1, -1, -1},
    {9, 0, 1, 5, 10, 3, 5, 3, 7, 3, 10, 2, -1, -1, -1, -1},
    {9, 8, 2, 9, 2, 1, 8, 7, 2, 10, 2, 5, 7, 5, 2, -1},
    {1, 3, 5, 3, 7, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 7, 0, 7, 1, 1, 7, 5, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 3, 9, 3, 5, 5, 3, 7, -1, -1, -1, -1, -1, -1, -1},
    {9, 8, 7, 5, 9, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {5, 8, 4, 5, 10, 8, 10, 11, 8, -1, -1, -1, -1, -1, -1, -1},
    {5, 0, 4, 5, 11, 0, 5, 10, 11, 11, 3, 0, -1, -1, -1, -1},
    {0, 1, 9, 8, 4, 10, 8, 10, 11, 10, 4, 5, -1, -1, -1, -1},
    {10, 11, 4, 10, 4, 5, 11, 3, 4, 9, 4, 1, 3, 1, 4, -1},
    {2, 5, 1, 2, 8, 5, 2, 11, 8, 4, 5, 8, -1, -1, -1, -1},
    {0, 4, 11, 0, 11, 3, 4, 5, 11, 2, 11, 1, 5, 1, 11, -1},
    {0, 2, 5, 0, 5, 9, 2, 11, 5, 4, 5, 8, 11, 8, 5, -1},
    {9, 4, 5, 2, 11, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 5, 10, 3, 5, 2, 3, 4, 5, 3, 8, 4, -1, -1, -1, -1},
    {5, 10, 2, 5, 2, 4, 4, 2, 0, -1, -1, -1, -1, -1, -1, -1},
    {3, 10, 2, 3, 5, 10, 3, 8, 5, 4, 5, 8, 0, 1, 9, -1},
    {5, 10, 2, 5, 2, 4, 1, 9, 2, 9, 4, 2, -1, -1, -1, -1},
    {8, 4, 5, 8, 5, 3, 3, 5, 1, -1, -1, -1, -1, -1, -1, -1},
    {0, 4, 5, 1, 0, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 4, 5, 8, 5, 3, 9, 0, 5, 0, 3, 5, -1, -1, -1, -1},
    {9, 4, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 11, 7, 4, 9, 11, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 4, 9, 7, 9, 11, 7, 9, 10, 11, -1, -1, -1, -1},
    {1, 10, 11, 1, 11, 4, 1, 4, 0, 7, 4, 11, -1, -1, -1, -1},
    {3, 1, 4, 3, 4, 8, 1, 10, 4, 7, 4, 11, 10, 11, 4, -1},
    {4, 11, 7, 9, 11, 4, 9, 2, 11, 9, 1, 2, -1, -1, -1, -1},
    {9, 7, 4, 9, 11, 7, 9, 1, 11, 2, 11, 1, 0, 8, 3, -1},
    {11, 7, 4, 11, 4, 2, 2, 4, 0, -1, -1, -1, -1, -1, -1, -1},
    {11, 7, 4, 11, 4, 2, 8, 3, 4, 3, 2, 4, -1, -1, -1, -1},
    {2, 9, 10, 2, 7, 9, 2, 3, 7, 7, 4, 9, -1, -1, -1, -1},
    {9, 10, 7, 9, 7, 4, 10, 2, 7, 8, 7, 0, 2, 0, 7, -1},
    {3, 7, 10, 3, 10, 2, 7, 4, 10, 1, 10, 0, 4, 0, 10, -1},
    {1, 10, 2, 8, 7, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 1, 4, 1, 7, 7, 1, 3, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 1, 4, 1, 7, 0, 8, 1, 8, 7, 1, -1, -1, -1, -1},
    {4, 0, 3, 7, 4, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 8, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 10, 8, 10, 11, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 9, 3, 9, 11, 11, 9, 10, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 10, 0, 10, 8, 8, 10, 11, -1, -1, -1, -1, -1, -1, -1},
    {3, 1, 10, 11, 3, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 11, 1, 11, 9, 9, 11, 8, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 9, 3, 9, 11, 1, 2, 9, 2, 11, 9, -1, -1, -1, -1},
    {0, 2, 11, 8, 0, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 2, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 8, 2, 8, 10, 10, 8, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 10, 2, 0, 9, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 8, 2, 8, 10, 0, 1, 8, 1, 10, 8, -1, -1, -1, -1},
    {1, 10, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 3, 8, 9, 1, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 9, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 3, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}
};

// Local corner offsets of a unit cube matching Paul Bourke's Marching Cubes edge/tri tables.
constexpr int kCornerOffset[8][3] = {
    {0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1},
    {0, 1, 0}, {1, 1, 0}, {1, 1, 1}, {0, 1, 1}
};

// A sphere contributes only when every value that reaches the grid is finite and positive.
// NaN fails every comparison, so `radius <= 0` alone lets it through; casting a NaN or
// infinite grid coordinate to int is undefined behaviour.
bool IsActive(const Sphere& s) {
    return std::isfinite(s.position[0]) && std::isfinite(s.position[1]) && std::isfinite(s.position[2]) &&
        std::isfinite(s.weight) &&
        std::isfinite(s.color[0]) && std::isfinite(s.color[1]) && std::isfinite(s.color[2]) && std::isfinite(s.color[3]) &&
        s.weight > 0.0f;
}

// What the surface is made of. `shapes` is empty for balls alone: they pay nothing for the others (#489).
struct Balls {
    const Sphere* spheres;
    std::size_t count;
    std::vector<shape_rule::Ready> shapes;
    float core = 0.0f;

    bool active(std::size_t i) const {
        const auto& s = spheres[i];
        return IsActive(s) && (shapes.empty() ? std::isfinite(s.radius) && s.radius > 0.0f : shapes[i].exists);
    }
    // null: a ball
    const shape_rule::Ready* shape(std::size_t i) const { return shapes.empty() || shapes[i].kind == 0 ? nullptr : &shapes[i]; }
    float reach(std::size_t i, int axis) const { return shapes.empty() ? spheres[i].radius : shapes[i].reach[axis]; }
};

// The grid of points over the balls. Its points are kept in bricks of 8 x 8 x 8, and only bricks that a ball reaches exist
// (#499): everywhere else the field is 0 and no triangle can be.
constexpr std::int32_t kBrick = 8;
constexpr std::int32_t kBrickRows = kBrick * kBrick;
constexpr std::int32_t kBrickPoints = kBrickRows * kBrick;
constexpr std::int32_t kMaxAxis = 96;
constexpr std::size_t kThreadedReaches = 256; // balls times the bricks they reach

struct Grid {
    float origin[3]{};
    float voxel = 0.0f;
    std::int32_t size[3]{};
    std::int32_t bricks[3]{};

    float coordinate(int axis, std::int32_t point) const { return origin[axis] + static_cast<float>(point) * voxel; }
    std::size_t brickAt(std::int32_t x, std::int32_t y, std::int32_t z) const {
        return static_cast<std::size_t>(x) + static_cast<std::size_t>(bricks[0]) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(bricks[1]) * static_cast<std::size_t>(z));
    }
};

bool MakeGrid(const Balls& balls, const Settings& settings, Grid& grid) {
    if (!balls.spheres || balls.count == 0 || !std::isfinite(settings.isoLevel) || !std::isfinite(settings.voxelSize) ||
        settings.isoLevel <= 0.0f || settings.voxelSize <= 0.0f) {
        return false;
    }
    const std::int32_t maxRes = std::clamp(settings.maxGridResolution, 8, kMaxAxis);
    float minP[3]{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    float maxP[3]{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
    bool anyActive = false;
    for (std::size_t i = 0; i < balls.count; ++i) {
        const auto& s = balls.spheres[i];
        if (!balls.active(i)) continue;
        anyActive = true;
        for (int a = 0; a < 3; ++a) {
            minP[a] = std::min(minP[a], s.position[a] - balls.reach(i, a));
            maxP[a] = std::max(maxP[a], s.position[a] + balls.reach(i, a));
        }
    }
    if (!anyActive) return false;

    float voxel = settings.voxelSize;
    for (int a = 0; a < 3; ++a) {
        minP[a] -= voxel;
        maxP[a] += voxel;
        voxel = std::max(voxel, (maxP[a] - minP[a]) / static_cast<float>(maxRes - 1));
    }
    // Finite but huge spheres can still overflow the bounds to infinity.
    for (int a = 0; a < 3; ++a)
        if (!std::isfinite(minP[a]) || !std::isfinite(maxP[a])) return false;
    if (!std::isfinite(voxel) || voxel <= 0.0f) return false;

    grid.voxel = voxel;
    for (int a = 0; a < 3; ++a) {
        grid.origin[a] = minP[a];
        grid.size[a] = std::clamp(static_cast<std::int32_t>(std::ceil((maxP[a] - minP[a]) / voxel)) + 1, 2, maxRes);
        grid.bricks[a] = (grid.size[a] + kBrick - 1) / kBrick;
    }
    return true;
}

// The squared distances of a ball's centre to the 8 points of a brick along one axis.
void SquaredDistances(const Grid& grid, const Sphere& s, int axis, std::int32_t brick, float (&out)[kBrick]) {
    for (std::int32_t i = 0; i < kBrick; ++i) {
        const float d = grid.coordinate(axis, brick * kBrick + i) - s.position[axis];
        out[i] = d * d;
    }
}

// The points of a brick along one axis, from the ball's centre.
void Offsets(const Grid& grid, const Sphere& s, int axis, std::int32_t brick, float (&out)[kBrick]) {
    for (std::int32_t i = 0; i < kBrick; ++i) out[i] = grid.coordinate(axis, brick * kBrick + i) - s.position[axis];
}

// False when the shape reaches no point within `around` of the middle of a brick, or of a row of it. Its distance grows no faster than the way to it.
bool Reaches(const shape_rule::Ready& shape, const float (&middle)[3], float around) {
    return shape_rule::distance(shape, middle) < shape.melt + around;
}

// A brick's row of 8 points.
struct Row8 {
    math::Float4 half[2];
    static Row8 load(const float* from) { return {{math::Float4::load(from), math::Float4::load(from + 4)}}; }
};

// to += row * scale
void AddRow(float* to, const Row8& row, math::Float4 scale) {
    for (int i = 0; i < 2; ++i) (math::Float4::load(to + i * 4) + row.half[i] * scale).store(to + i * 4);
}

// Which balls reach which brick, the balls of a brick in their given order: every sum below then adds in that order,
// whoever does the brick.
struct Bricks {
    struct Place { std::int32_t x, y, z; };
    std::vector<std::int32_t> table;       // brick of the grid -> index of an existing brick, or -1
    std::vector<Place> places;             // x fastest, then y, then z
    std::vector<std::uint32_t> firstBall;  // places.size() + 1
    std::vector<std::uint32_t> balls;
    std::unique_ptr<float[]> density;      // kBrickPoints a brick
    std::unique_ptr<float[]> color;        // 4 x kBrickPoints a brick, one channel after the other; only next to the surface
};

void FindBricks(const Balls& balls, const Grid& grid, Bricks& out) {
    struct Reach { std::uint32_t brick, ball; };
    std::vector<Reach> reaches;
    std::vector<std::uint32_t> counts(grid.brickAt(0, 0, grid.bricks[2]), 0u);
    float nearest[3][kMaxAxis / kBrick]{};
    const float half = 0.5f * static_cast<float>(kBrick - 1) * grid.voxel; // from the middle of a brick to its outer points
    for (std::size_t i = 0; i < balls.count; ++i) {
        const auto& s = balls.spheres[i];
        if (!balls.active(i)) continue;
        const auto* shape = balls.shape(i);
        const float invR2 = 1.0f / (s.radius * s.radius);
        std::int32_t first[3], last[3];
        for (int a = 0; a < 3; ++a) {
            const auto low = std::max<std::int32_t>(0, static_cast<std::int32_t>(std::floor((s.position[a] - balls.reach(i, a) - grid.origin[a]) / grid.voxel)));
            const auto high = std::min<std::int32_t>(grid.size[a] - 1, static_cast<std::int32_t>(std::ceil((s.position[a] + balls.reach(i, a) - grid.origin[a]) / grid.voxel)));
            first[a] = low / kBrick;
            last[a] = high / kBrick;
            for (std::int32_t b = first[a]; !shape && b <= last[a]; ++b) {
                float d2[kBrick];
                SquaredDistances(grid, s, a, b, d2);
                nearest[a][b] = *std::min_element(d2, d2 + kBrick);
            }
        }
        for (std::int32_t z = first[2]; z <= last[2]; ++z)
            for (std::int32_t y = first[1]; y <= last[1]; ++y)
                for (std::int32_t x = first[0]; x <= last[0]; ++x) {
                    if (shape) {
                        const float middle[3]{grid.coordinate(0, x * kBrick) + half - s.position[0], grid.coordinate(1, y * kBrick) + half - s.position[1],
                            grid.coordinate(2, z * kBrick) + half - s.position[2]};
                        if (!Reaches(*shape, middle, half * 1.7321f)) continue;
                    }
                    // The same sum as for a point, of the least of each axis: no point of the brick is nearer.
                    else if (!((nearest[0][x] + nearest[1][y] + nearest[2][z]) * invR2 < 1.0f)) continue;
                    const auto brick = static_cast<std::uint32_t>(grid.brickAt(x, y, z));
                    reaches.push_back({brick, static_cast<std::uint32_t>(i)});
                    ++counts[brick];
                }
    }
    out.table.assign(counts.size(), -1);
    out.firstBall.push_back(0);
    for (std::int32_t z = 0; z < grid.bricks[2]; ++z)
        for (std::int32_t y = 0; y < grid.bricks[1]; ++y)
            for (std::int32_t x = 0; x < grid.bricks[0]; ++x) {
                const auto brick = grid.brickAt(x, y, z);
                if (counts[brick] == 0) continue;
                out.table[brick] = static_cast<std::int32_t>(out.places.size());
                out.places.push_back({x, y, z});
                out.firstBall.push_back(out.firstBall.back() + counts[brick]);
            }
    out.balls.resize(reaches.size());
    std::vector<std::uint32_t> next(out.firstBall.begin(), out.firstBall.end() - 1);
    for (const auto& reach : reaches) out.balls[next[static_cast<std::size_t>(out.table[reach.brick])]++] = reach.ball;
}

// add(row, field, ball) for each row of the brick that the ball reaches; rows(row) says which rows are asked for.
template <typename Rows, typename Add>
void ForBallRows(const Balls& balls, const Grid& grid, const Bricks& bricks, std::size_t brick, Rows&& rows, Add&& add) {
    const auto& place = bricks.places[brick];
    for (std::uint32_t b = bricks.firstBall[brick]; b < bricks.firstBall[brick + 1]; ++b) {
        const auto& s = balls.spheres[bricks.balls[b]];
        if (const auto* shape = balls.shape(bricks.balls[b])) {
            float dx[kBrick], dy[kBrick], dz[kBrick], values[kBrick];
            Offsets(grid, s, 0, place.x, dx);
            Offsets(grid, s, 1, place.y, dy);
            Offsets(grid, s, 2, place.z, dz);
            const float half = 0.5f * static_cast<float>(kBrick - 1) * grid.voxel;
            for (std::int32_t row = 0; row < kBrickRows; ++row) {
                const float y = dy[row % kBrick], z = dz[row / kBrick];
                if (!rows(row) || !Reaches(*shape, {dx[0] + half, y, z}, half * 1.0001f)) continue;
                shape_rule::fieldRow(*shape, dx, y, z, balls.core, values);
                auto field = Row8::load(values);
                for (auto& part : field.half) part = part * math::Float4::all(s.weight);
                add(row, field, s);
            }
            continue;
        }
        const float invR2 = 1.0f / (s.radius * s.radius);
        float dx2[kBrick], dy2[kBrick], dz2[kBrick];
        SquaredDistances(grid, s, 0, place.x, dx2);
        SquaredDistances(grid, s, 1, place.y, dy2);
        SquaredDistances(grid, s, 2, place.z, dz2);
        const auto x2 = Row8::load(dx2);
        const auto inverse = math::Float4::all(invR2), one = math::Float4::all(1.0f), weight = math::Float4::all(s.weight);
        for (std::int32_t row = 0; row < kBrickRows; ++row) {
            const float y2 = dy2[row % kBrick], z2 = dz2[row / kBrick];
            if (!rows(row) || !((y2 + z2) * invR2 < 1.0f)) continue;
            Row8 field;
            for (int i = 0; i < 2; ++i) {
                const auto q = (one - (x2.half[i] + math::Float4::all(y2) + math::Float4::all(z2)) * inverse).positive();
                field.half[i] = weight * q * q * q;
            }
            add(row, field, s);
        }
    }
}

int CountBits(std::uint64_t v) {
    v -= v >> 1 & 0x5555555555555555ull;
    v = (v & 0x3333333333333333ull) + (v >> 2 & 0x3333333333333333ull);
    return static_cast<int>(((v + (v >> 4)) & 0x0f0f0f0f0f0f0f0full) * 0x0101010101010101ull >> 56);
}

// One bit for each point along x.
struct RowBits {
    std::uint64_t word[2]{};

    void setByte(std::int32_t index, std::uint8_t value) { word[index / 8] |= static_cast<std::uint64_t>(value) << (index % 8 * 8); }
    std::uint8_t byte(std::int32_t index) const { return static_cast<std::uint8_t>(word[index / 8] >> (index % 8 * 8)); }
    int bit(std::int32_t x) const { return static_cast<int>(word[x / 64] >> (x % 64) & 1u); }
    bool any() const { return (word[0] | word[1]) != 0; }
    // Each point gets the bit of the point after it / before it.
    RowBits after() const { return {{word[0] >> 1 | word[1] << 63, word[1] >> 1}}; }
    RowBits before() const { return {{word[0] << 1, word[1] << 1 | word[0] >> 63}}; }
    friend RowBits operator|(RowBits a, RowBits b) { return {{a.word[0] | b.word[0], a.word[1] | b.word[1]}}; }
    friend RowBits operator&(RowBits a, RowBits b) { return {{a.word[0] & b.word[0], a.word[1] & b.word[1]}}; }
    friend RowBits operator^(RowBits a, RowBits b) { return {{a.word[0] ^ b.word[0], a.word[1] ^ b.word[1]}}; }
    // The first count points.
    static RowBits first(std::int32_t count) {
        const auto low = [](std::int32_t n) { return n <= 0 ? 0ull : n >= 64 ? ~0ull : (1ull << n) - 1; };
        return {{low(count), low(count - 64)}};
    }
    template <typename Visit> void each(Visit&& visit) const {
        for (int w = 0; w < 2; ++w)
            for (auto rest = word[w]; rest != 0; rest &= rest - 1) visit(w * 64 + CountBits((rest & (~rest + 1)) - 1));
    }
};

// Which points are inside the surface, a row of bits for each (y, z).
struct Inside {
    std::int32_t ny = 0, nz = 0;
    std::vector<RowBits> rows;
    RowBits& at(std::int32_t y, std::int32_t z) { return rows[static_cast<std::size_t>(z) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(y)]; }
    const RowBits& at(std::int32_t y, std::int32_t z) const { return const_cast<Inside*>(this)->at(y, z); }
};

// The vertices of the surface, one for each pair of neighbouring points with the surface between them. They are numbered
// row by row (first the pairs along x, then along y, then along z), so that a triangle finds its vertices by counting bits.
struct Pairs {
    RowBits bits;
    std::uint32_t first = 0;
    std::uint32_t vertex(std::int32_t x) const {
        const auto before = bits & RowBits::first(x);
        return first + static_cast<std::uint32_t>(CountBits(before.word[0]) + CountBits(before.word[1]));
    }
};
struct VertexRow { std::uint32_t first[3]{}; };

RowBits PairsAlong(const Inside& inside, std::int32_t nx, int axis, std::int32_t y, std::int32_t z) {
    const auto& row = inside.at(y, z);
    if (axis == 0) return (row ^ row.after()) & RowBits::first(nx - 1);
    if (axis == 1) return y + 1 < inside.ny ? row ^ inside.at(y + 1, z) : RowBits{};
    return z + 1 < inside.nz ? row ^ inside.at(y, z + 1) : RowBits{};
}

// Where a cell's edge finds its vertex: the axis it goes along and its lower end in the cell.
struct CellEdge { int axis, x, y, z; };
constexpr CellEdge kCellEdges[12] = {
    {0, 0, 0, 0}, {2, 1, 0, 0}, {0, 0, 0, 1}, {2, 0, 0, 0},
    {0, 0, 1, 0}, {2, 1, 1, 0}, {0, 0, 1, 1}, {2, 0, 1, 0},
    {1, 0, 0, 0}, {1, 1, 0, 0}, {1, 1, 0, 1}, {1, 0, 0, 1}
};

// Everything a vertex reads: the field, its slope and the colours at a point of the grid.
struct Field {
    const Grid& grid;
    const Bricks& bricks;

    // The point's place in the bricks, or -1 where no ball is.
    std::ptrdiff_t find(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto brick = bricks.table[grid.brickAt(x / kBrick, y / kBrick, z / kBrick)];
        if (brick < 0) return -1;
        return static_cast<std::ptrdiff_t>(brick) * kBrickPoints + (z % kBrick * kBrick + y % kBrick) * kBrick + x % kBrick;
    }
    float density(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const auto at = find(std::clamp(x, 0, grid.size[0] - 1), std::clamp(y, 0, grid.size[1] - 1), std::clamp(z, 0, grid.size[2] - 1));
        return at < 0 ? 0.0f : bricks.density[static_cast<std::size_t>(at)];
    }
    std::array<float, 3> normal(std::int32_t x, std::int32_t y, std::int32_t z) const {
        const float gx = density(x - 1, y, z) - density(x + 1, y, z);
        const float gy = density(x, y - 1, z) - density(x, y + 1, z);
        const float gz = density(x, y, z - 1) - density(x, y, z + 1);
        const float len = std::sqrt(gx * gx + gy * gy + gz * gz);
        if (len > 1e-6f) return {gx / len, gy / len, gz / len};
        return {0.0f, 1.0f, 0.0f};
    }
    float colorSum(std::ptrdiff_t at, int channel) const {
        const auto brick = static_cast<std::size_t>(at) / kBrickPoints, point = static_cast<std::size_t>(at) % kBrickPoints;
        return bricks.color[(brick * 4 + static_cast<std::size_t>(channel)) * kBrickPoints + point];
    }

    // The surface between the neighbouring points a and b, one inside and one outside.
    Vertex vertex(const std::int32_t (&a)[3], const std::int32_t (&b)[3], float iso) const {
        const auto ia = find(a[0], a[1], a[2]), ib = find(b[0], b[1], b[2]);
        const float da = ia < 0 ? 0.0f : bricks.density[static_cast<std::size_t>(ia)];
        const float db = ib < 0 ? 0.0f : bricks.density[static_cast<std::size_t>(ib)];
        float t = 0.5f;
        const float denom = db - da;
        if (std::abs(denom) > 1e-6f) t = std::clamp((iso - da) / denom, 0.0f, 1.0f);

        Vertex v;
        for (int k = 0; k < 3; ++k)
            v.position[k] = grid.origin[k] + (static_cast<float>(a[k]) + t * static_cast<float>(b[k] - a[k])) * grid.voxel;
        const auto na = normal(a[0], a[1], a[2]);
        const auto nb = normal(b[0], b[1], b[2]);
        const float n0 = na[0] + t * (nb[0] - na[0]);
        const float n1 = na[1] + t * (nb[1] - na[1]);
        const float n2 = na[2] + t * (nb[2] - na[2]);
        const float nlen = std::sqrt(n0 * n0 + n1 * n1 + n2 * n2);
        if (nlen > 1e-6f) {
            v.normal[0] = n0 / nlen;
            v.normal[1] = n1 / nlen;
            v.normal[2] = n2 / nlen;
        }
        v.uv[0] = v.position[0];
        v.uv[1] = v.position[2];
        for (int c = 0; c < 4; ++c) {
            const float ca = da > 1e-6f ? colorSum(ia, c) / da : (c == 3 ? 1.0f : 0.0f);
            const float cb = db > 1e-6f ? colorSum(ib, c) / db : (c == 3 ? 1.0f : 0.0f);
            v.color[c] = (da > 1e-6f && db > 1e-6f) ? (ca + t * (cb - ca)) : (da > 1e-6f ? ca : cb); // may leave 0 to 1 (#567)
        }
        return v;
    }
};

// Triangle corners of each of the 256 cases.
struct CornerCounts {
    std::uint8_t of[256]{};
    constexpr CornerCounts() {
        for (int cube = 0; cube < 256; ++cube)
            while (kTriTable[cube][of[cube]] != -1) ++of[cube];
    }
};
constexpr CornerCounts kCornerCounts{};

// work(index) for each index, on the game's threads. Each index writes only what is its own, so the threads change nothing.
template <typename Work>
void ForEach(const Threads& threads, std::size_t count, Work&& work) {
    using Type = std::remove_reference_t<Work>;
    parallelFor(threads, static_cast<std::uint32_t>(count),
        [](void* context, std::uint32_t index) noexcept { (*static_cast<Type*>(context))(index); }, &work);
}

} // namespace metaball_mesher_detail
using namespace metaball_mesher_detail;

const int* TriTable() {
    return &kTriTable[0][0];
}

Mesh BuildMesh(const Sphere* spheres, std::size_t count, const Settings& settings, const Threads& gameThreads, const Shape* shapes) {
    Mesh mesh;
    Grid grid;
    Balls balls{spheres, count, {}, SurfaceCore(settings.isoLevel)};
    if (spheres && shapes) {
        balls.shapes.reserve(count);
        for (std::size_t i = 0; i < count; ++i) balls.shapes.push_back(shape_rule::ready(shapes[i], spheres[i].radius, settings.voxelSize));
    }
    if (!MakeGrid(balls, settings, grid)) return mesh;
    Bricks bricks;
    FindBricks(balls, grid, bricks);
    const auto brickCount = bricks.places.size();
    // A small surface is done before other threads wake up.
    const auto threads = bricks.balls.size() < kThreadedReaches ? Threads{} : gameThreads;
    const float iso = settings.isoLevel;

    // The field, and which points are inside.
    Inside inside{grid.size[1], grid.size[2], std::vector<RowBits>(static_cast<std::size_t>(grid.size[1]) * static_cast<std::size_t>(grid.size[2]))};
    bricks.density.reset(new float[brickCount * kBrickPoints]);
    const auto inGrid = [&](const Bricks::Place& place, std::int32_t row) {
        return place.y * kBrick + row % kBrick < grid.size[1] && place.z * kBrick + row / kBrick < grid.size[2];
    };
    const auto points = RowBits::first(grid.size[0]);
    std::vector<std::uint8_t> insideBytes(brickCount * kBrickRows);
    ForEach(threads, brickCount, [&](std::size_t brick) {
        float* density = bricks.density.get() + brick * kBrickPoints;
        std::fill_n(density, kBrickPoints, 0.0f);
        ForBallRows(balls, grid, bricks, brick, [](std::int32_t) { return true; },
            [&](std::int32_t row, const Row8& field, const Sphere&) { AddRow(density + row * kBrick, field, math::Float4::all(1.0f)); });
        for (std::int32_t row = 0; row < kBrickRows; ++row) {
            unsigned bits = 0;
            for (std::int32_t i = 0; i < kBrick; ++i) bits |= static_cast<unsigned>(density[row * kBrick + i] >= iso) << i;
            insideBytes[brick * kBrickRows + static_cast<std::size_t>(row)] = static_cast<std::uint8_t>(bits);
        }
    });
    for (std::size_t brick = 0; brick < brickCount; ++brick) {
        const auto& place = bricks.places[brick];
        for (std::int32_t row = 0; row < kBrickRows; ++row) {
            const auto bits = insideBytes[brick * kBrickRows + static_cast<std::size_t>(row)];
            if (bits != 0 && inGrid(place, row))
                inside.at(place.y * kBrick + row % kBrick, place.z * kBrick + row / kBrick)
                    .setByte(place.x, static_cast<std::uint8_t>(bits & points.byte(place.x)));
        }
    }

    // Colours only for the points next to the surface.
    Inside nextToSurface{inside.ny, inside.nz, std::vector<RowBits>(inside.rows.size())};
    ForEach(threads, static_cast<std::size_t>(inside.nz), [&](std::size_t layer) {
        const auto z = static_cast<std::int32_t>(layer);
        for (std::int32_t y = 0; y < inside.ny; ++y) {
            const auto row = inside.at(y, z);
            const auto along = PairsAlong(inside, grid.size[0], 0, y, z);
            auto out = along | along.before();
            if (y > 0) out = out | (row ^ inside.at(y - 1, z));
            if (y + 1 < inside.ny) out = out | (row ^ inside.at(y + 1, z));
            if (z > 0) out = out | (row ^ inside.at(y, z - 1));
            if (z + 1 < inside.nz) out = out | (row ^ inside.at(y, z + 1));
            nextToSurface.at(y, z) = out;
        }
    });
    bricks.color.reset(new float[brickCount * kBrickPoints * 4]);
    ForEach(threads, brickCount, [&](std::size_t brick) {
        const auto& place = bricks.places[brick];
        std::uint64_t asked = 0;
        for (std::int32_t row = 0; row < kBrickRows; ++row)
            if (inGrid(place, row) && nextToSurface.at(place.y * kBrick + row % kBrick, place.z * kBrick + row / kBrick).byte(place.x) != 0)
                asked |= 1ull << row;
        if (asked == 0) return;
        float* color = bricks.color.get() + brick * kBrickPoints * 4;
        for (std::int32_t row = 0; row < kBrickRows; ++row)
            for (int c = 0; (asked >> row & 1u) != 0 && c < 4; ++c) std::fill_n(color + c * kBrickPoints + row * kBrick, kBrick, 0.0f);
        ForBallRows(balls, grid, bricks, brick, [asked](std::int32_t row) { return (asked >> row & 1u) != 0; },
            [&](std::int32_t row, const Row8& field, const Sphere& s) {
                for (int c = 0; c < 4; ++c) AddRow(color + c * kBrickPoints + row * kBrick, field, math::Float4::all(s.color[c]));
            });
    });

    // One vertex for each place where the surface crosses the grid, shared by the triangles around it.
    const auto rowAt = [&](std::int32_t y, std::int32_t z) {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(grid.size[1]) + static_cast<std::size_t>(y);
    };
    std::vector<VertexRow> vertexRows(inside.rows.size());
    std::uint32_t vertexCount = 0;
    for (std::int32_t z = 0; z < grid.size[2]; ++z)
        for (std::int32_t y = 0; y < grid.size[1]; ++y)
            for (int axis = 0; axis < 3; ++axis) {
                const auto bits = PairsAlong(inside, grid.size[0], axis, y, z);
                vertexRows[rowAt(y, z)].first[axis] = vertexCount;
                vertexCount += static_cast<std::uint32_t>(CountBits(bits.word[0]) + CountBits(bits.word[1]));
            }
    if (vertexCount == 0) return mesh;
    mesh.vertices.resize(vertexCount);
    const Field field{grid, bricks};
    ForEach(threads, static_cast<std::size_t>(grid.size[2]), [&](std::size_t layer) {
        const auto z = static_cast<std::int32_t>(layer);
        for (std::int32_t y = 0; y < grid.size[1]; ++y)
            for (int axis = 0; axis < 3; ++axis) {
                auto* out = mesh.vertices.data() + vertexRows[rowAt(y, z)].first[axis];
                PairsAlong(inside, grid.size[0], axis, y, z).each([&](std::int32_t x) {
                    *out++ = field.vertex({x, y, z}, {x + (axis == 0), y + (axis == 1), z + (axis == 2)}, iso);
                });
            }
    });

    // The triangles of the cells that the surface passes through: x fastest, then y, then z. First how many corners each
    // layer of cells has, then each layer writes its own.
    const auto cellsOfRow = RowBits::first(grid.size[0] - 1);
    const auto forCells = [&](std::int32_t z, auto&& row, auto&& cell) {
        for (std::int32_t y = 0; y < grid.size[1] - 1; ++y) {
            const RowBits rows[4]{inside.at(y, z), inside.at(y, z + 1), inside.at(y + 1, z), inside.at(y + 1, z + 1)};
            const auto any = rows[0] | rows[1] | rows[2] | rows[3];
            if (!any.any()) continue;
            const auto all = rows[0] & rows[1] & rows[2] & rows[3];
            const auto mixed = ((any | any.after()) ^ (all & all.after())) & cellsOfRow;
            if (!mixed.any()) continue;
            row(y);
            mixed.each([&](std::int32_t x) {
                int cube = 0;
                for (int c = 0; c < 8; ++c)
                    cube |= rows[kCornerOffset[c][1] * 2 + kCornerOffset[c][2]].bit(x + kCornerOffset[c][0]) << c;
                cell(x, cube);
            });
        }
    };
    const auto layers = static_cast<std::size_t>(grid.size[2] - 1);
    std::vector<std::size_t> firstCorner(layers + 1, 0);
    ForEach(threads, layers, [&](std::size_t z) {
        std::size_t corners = 0;
        forCells(static_cast<std::int32_t>(z), [](std::int32_t) {}, [&](std::int32_t, int cube) { corners += kCornerCounts.of[cube]; });
        firstCorner[z + 1] = corners;
    });
    for (std::size_t z = 0; z < layers; ++z) firstCorner[z + 1] += firstCorner[z];
    mesh.indices.resize(firstCorner[layers]);
    ForEach(threads, layers, [&](std::size_t layer) {
        if (firstCorner[layer] == firstCorner[layer + 1]) return;
        const auto z = static_cast<std::int32_t>(layer);
        auto* out = mesh.indices.data() + firstCorner[layer];
        Pairs pairs[3][4];
        forCells(z,
            [&](std::int32_t y) {
                for (int axis = 0; axis < 3; ++axis)
                    for (int corner = 0; corner < 4; ++corner) {
                        const auto py = y + corner / 2, pz = z + corner % 2;
                        pairs[axis][corner] = {PairsAlong(inside, grid.size[0], axis, py, pz), vertexRows[rowAt(py, pz)].first[axis]};
                    }
            },
            [&](std::int32_t x, int cube) {
                std::uint32_t vertices[12]{};
                for (int e = 0; e < 12; ++e) {
                    if ((kEdgeTable[cube] >> e & 1) == 0) continue;
                    const auto& edge = kCellEdges[e];
                    vertices[e] = pairs[edge.axis][edge.y * 2 + edge.z].vertex(x + edge.x);
                }
                for (int i = 0; kTriTable[cube][i] != -1; ++i) *out++ = vertices[kTriTable[cube][i]];
            });
    });
    return mesh;
}

} // namespace liberafx::metaball
