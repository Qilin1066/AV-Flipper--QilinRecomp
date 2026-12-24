// The known builds' shapes (region_match.hpp).
#include "region_match.hpp"

namespace qilin::region {

namespace {
namespace gmbe8p {
#include "shapes_gmbe8p.inc"
}
namespace gm2e8p {
#include "shapes_gm2e8p.inc"
}
namespace gfze01 {
#include "shapes_gfze01.inc"
}
namespace gfzj8p {
#include "shapes_gfzj8p.inc"
}

constexpr Shapes kShapes[] = {
    {"GMBE8P", gmbe8p::kFunctions, gmbe8p::kAddresses, gmbe8p::kRecipes, gmbe8p::kSites},
    {"GM2E8P", gm2e8p::kFunctions, gm2e8p::kAddresses, gm2e8p::kRecipes, gm2e8p::kSites},
    {"GFZE01", gfze01::kFunctions, gfze01::kAddresses, gfze01::kRecipes, gfze01::kSites},
    {"GFZJ8P", gfzj8p::kFunctions, gfzj8p::kAddresses, gfzj8p::kRecipes, gfzj8p::kSites},
};
}  // namespace

const Shapes* shapes_of(std::string_view known_disc_id) {
    for (const Shapes& s : kShapes)
        if (s.disc_id == known_disc_id) return &s;
    return nullptr;
}

}  // namespace qilin::region
