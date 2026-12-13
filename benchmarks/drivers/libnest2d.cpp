// A driver for libnest2d (harness.py, run_libnest2d): reads one job on stdin, writes one line per item on stdout.
//
// in:  CONFIG WIDTH HEIGHT DISTANCE ACCURACY       (coordinate units; the bin is the box (0,0)-(WIDTH,HEIGHT))
//      R angle...                                  (the allowed rotations, in degrees)
//      N, then per item: K x y ... (K points, clockwise, not closed)
// out: per item, in input order: item BIN X Y DEGREES  (the item turned about its origin, then moved; BIN -1: not placed)
//
// CONFIG  nfp-firstfit        NfpPlacer, first-fit selection (largest first), the library's own objective
//         nfp-firstfit-left   the same with an objective through the library's object_function hook: the pile's
//                             length along the sheet, then the item's own position (leftmost, then lowest)
//         nfp-djd-left        the DJD selection heuristic with that objective
//         bl-firstfit         BottomLeftPlacer, first-fit selection
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <libnest2d/libnest2d.hpp>

using namespace libnest2d;

template <class Selector>
static size_t nest_nfp(std::vector<Item>& items, const Box& bin, Coord distance, float accuracy,
                  const std::vector<Radians>& rotations, bool left)
{
    NestConfig<NfpPlacer, Selector> config;
    auto& placer = config.placer_config;
    placer.rotations = rotations;
    placer.accuracy = accuracy;
    placer.parallel = false;
    placer.starting_point = NfpPlacer::Config::Alignment::BOTTOM_LEFT;
    placer.alignment = NfpPlacer::Config::Alignment::BOTTOM_LEFT;  // the finished pile is moved into that corner
    Box pile_box;
    bool empty = true;
    double width = double(bin.width()), height = double(bin.height());
    if (left) {
        placer.before_packing = [&pile_box, &empty](const nfp::Shapes<PolygonImpl>& pile,
                                                    const NfpPlacer::Config::ItemGroup&,
                                                    const NfpPlacer::Config::ItemGroup&) {
            empty = pile.empty();
            if (!empty) pile_box = sl::boundingBox(pile);
        };
        placer.object_function = [&pile_box, &empty, width, height](const Item& item) {
            auto box = item.boundingBox();
            auto full = empty ? box : sl::boundingBox(pile_box, box);
            // As in the library's own objective, a pile larger than the bin costs the square of what sticks out.
            double over = std::max(0.0, double(full.width()) - width) + std::max(0.0, double(full.height()) - height);
            return over * over + double(full.width()) / width
                   + 0.1 * double(getX(box.minCorner()) - getX(full.minCorner())) / width
                   + 0.01 * double(getY(box.minCorner()) - getY(full.minCorner())) / height;
        };
    }
    return nest<NfpPlacer, Selector>(items, bin, distance, config);
}


int main()
{
    std::string name;
    double width, height, distance, accuracy;
    size_t count;
    std::cin >> name >> width >> height >> distance >> accuracy >> count;
    std::vector<Radians> rotations;
    for (size_t i = 0; i < count; i++) {
        double degrees;
        std::cin >> degrees;
        rotations.emplace_back(degrees * M_PI / 180.0);
    }
    std::cin >> count;
    std::vector<Item> items;
    for (size_t i = 0; i < count; i++) {
        size_t points;
        std::cin >> points;
        ClipperLib::Path path;
        for (size_t k = 0; k < points; k++) {
            double x, y;
            std::cin >> x >> y;
            path.emplace_back(ClipperLib::cInt(std::llround(x)), ClipperLib::cInt(std::llround(y)));
        }
        path.push_back(path.front());
        items.emplace_back(PolygonImpl(std::move(path)));
    }
    if (!std::cin) return 2;
    Box bin(Coord(std::llround(width)), Coord(std::llround(height)),
            {Coord(std::llround(width / 2)), Coord(std::llround(height / 2))});
    Coord gap = Coord(std::llround(distance));
    if (name == "nfp-firstfit") nest_nfp<FirstFitSelection>(items, bin, gap, float(accuracy), rotations, false);
    else if (name == "nfp-firstfit-left") nest_nfp<FirstFitSelection>(items, bin, gap, float(accuracy), rotations, true);
    else if (name == "nfp-djd-left") nest_nfp<DJDHeuristic>(items, bin, gap, float(accuracy), rotations, true);
    else if (name == "bl-firstfit") {
        NestConfig<BottomLeftPlacer, FirstFitSelection> config;
        config.placer_config.min_obj_distance = gap;
        config.placer_config.allow_rotations = rotations.size() > 1;
        nest<BottomLeftPlacer, FirstFitSelection>(items, bin, gap, config);
    } else return 2;
    std::cout.precision(17);
    for (Item& item : items)
        std::cout << "item " << item.binId() << ' ' << getX(item.translation()) << ' ' << getY(item.translation()) << ' '
                  << double(item.rotation()) * 180.0 / M_PI << '\n';
    return 0;
}
