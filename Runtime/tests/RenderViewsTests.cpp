// #128 per-view drawing rules (docs/design/camera-views.md "Drawing per view").
#include "liberafx/LbRenderViews.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>

using namespace liberafx::render_views;

namespace {

// Render View matrix: columns Right, Up, Forward, Position.
void view(double out[16], const double r[3], const double u[3], const double f[3], const double p[3])
{
    for (auto row = 0; row < 3; ++row)
    {
        out[row * 4 + 0] = r[row];
        out[row * 4 + 1] = u[row];
        out[row * 4 + 2] = f[row];
        out[row * 4 + 3] = p[row];
    }
    out[12] = out[13] = out[14] = 0;
    out[15] = 1;
}

bool near(double a, double b) { return std::fabs(a - b) < 1e-9; }

} // namespace

int main()
{
    // Names.
    assert(validName("Game") && validName("Mini_map2") && !validName("") && !validName("two words") &&
           !validName("dash-name") && !validName("abcdefghijklmnopqrstuvwxyz0123456"));
    assert(effective("") == kLbGame && effective("Minimap") == "Minimap");

    // An untagged camera draws Game only.
    assert(cameraDraws("", "") && cameraDraws("Game", "") && !cameraDraws("Minimap", ""));
    // A tagged camera draws exactly what it names.
    assert(cameraDraws("Minimap", "Minimap") && !cameraDraws("Game", "Minimap") && !cameraDraws("", "Minimap"));
    assert(cameraDraws("Game", "Game, Mirror") && cameraDraws("Mirror", "Game;Mirror") && cameraDraws("Mirror", " Game \t Mirror "));
    assert(!cameraDraws("mirror", "Mirror"));
    // Invalid tokens are ignored; a list with no valid name reads as untagged (Game).
    assert(cameraDraws("Game", "bad-name") && !cameraDraws("bad", "bad-name") && cameraDraws("UI", "bad-name,UI"));

    // Stereo centre of two eyes 6.4 cm apart, toed in slightly.
    const double up[3]{0, 1, 0};
    const double leftForward[3]{0.05, 0, 0.99874921777};
    const double rightForward[3]{-0.05, 0, 0.99874921777};
    const double leftRight[3]{0.99874921777, 0, -0.05};
    const double rightRight[3]{0.99874921777, 0, 0.05};
    const double leftPosition[3]{-0.032, 1.7, 0};
    const double rightPosition[3]{0.032, 1.7, 0};
    double left[16], right[16], centre[16];
    view(left, leftRight, up, leftForward, leftPosition);
    view(right, rightRight, up, rightForward, rightPosition);
    assert(stereoCentre(left, right, centre) == liberafx::Result::Ok);
    assert(near(centre[3], 0) && near(centre[7], 1.7) && near(centre[11], 0)); // position
    assert(near(centre[2], 0) && near(centre[6], 0) && near(centre[10], 1));   // forward
    assert(near(centre[1], 0) && near(centre[5], 1) && near(centre[9], 0));    // up
    assert(near(centre[0], 1) && near(centre[4], 0) && near(centre[8], 0));    // right keeps its handedness
    assert(near(centre[15], 1) && near(centre[12], 0));
    // Mirrored handedness stays mirrored.
    const double mirroredLeft[3]{-0.99874921777, 0, 0.05};
    const double mirroredRight[3]{-0.99874921777, 0, -0.05};
    view(left, mirroredLeft, up, leftForward, leftPosition);
    view(right, mirroredRight, up, rightForward, rightPosition);
    assert(stereoCentre(left, right, centre) == liberafx::Result::Ok && near(centre[0], -1));
    // Opposite forwards are degenerate; non-finite input is rejected.
    const double back[3]{0, 0, -1}, front[3]{0, 0, 1}, x[3]{1, 0, 0};
    view(left, x, up, front, leftPosition);
    view(right, x, up, back, rightPosition);
    assert(stereoCentre(left, right, centre) == liberafx::Result::InvalidArgument);
    left[0] = NAN;
    assert(stereoCentre(left, right, centre) == liberafx::Result::NonFinite);
    assert(stereoCentre(nullptr, right, centre) == liberafx::Result::InvalidArgument);

    // sameView: within tolerance only.
    double a[16], b[16];
    view(a, x, up, front, leftPosition);
    view(b, x, up, front, leftPosition);
    const double projection[4]{0, 1.2, 1.5, 0.1}, other[4]{0, 1.2, 1.5, 0.2};
    assert(sameView(a, projection, b, projection, 0));
    b[3] += 1e-4;
    assert(!sameView(a, projection, b, projection, 1e-6) && sameView(a, projection, b, projection, 1e-3));
    assert(!sameView(a, projection, a, other, 1e-3));
    return 0;
}
