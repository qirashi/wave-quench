#include "core/ducking.hpp"

namespace wwtools {

std::vector<Duck> read_ducks(const NodeView& bus_initial) {
    std::vector<Duck> ducks;
    for (const NodeView& item : bus_initial.list("ToDuckList").items()) {
        ducks.push_back({item.integer_or("BusID", 0), item.number_or("DuckVolume", 0),
                         item.number_or("FadeOutTime", 0), item.number_or("FadeInTime", 0),
                         static_cast<CurveShape>(item.integer_or("eFadeCurve", 4)),
                         item.integer_or("TargetProp", 0)});
    }
    return ducks;
}

}  // namespace wwtools
