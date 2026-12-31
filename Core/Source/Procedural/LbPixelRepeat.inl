// The run of a repeated picture (#542, docs/design/snow-crystals.md): one program again and again, each time over the picture of the
// step before. It runs at export and in the editor, never in a game. LbPixelInterpreter.cpp includes it after the shaders' text.
//
// The result has the bits of the plain way, every cell through EvaluatePixel. It is quicker because
// - the steps are read once and then run over blocks of cells, instead of being read again at each cell,
// - what does not depend on the last picture is calculated once, since no step knows how many ran before it,
// - lanes that nobody reads are left out, and one number in all four lanes is one lane,
// - a block whose cells and whose neighbours stayed the same in the last step is not calculated: the result would be the same.
namespace liberafx::procedural_pixel_detail
{
using namespace liberafx::gpu_reference;
using math::Float4;

// The cells of a picture and those around it. A cell is named by a place: (x, y) from the top left corner, or with the six-fold mirror
// steps along two axes 60 degrees apart from the middle, of which only the twelfth 0 <= y <= x is there; the others mirror it.
// Six-fold cells stand ring by ring, so the first rings of a picture are the start of its values.
class RepeatCells final
{
public:
    RepeatCells(std::uint32_t size, bool sixFold, bool keepsStart) : size_(static_cast<int>(size)), sixFold_(sixFold), keepsStart_(keepsStart)
    {
        if (sixFold)
        {
            for (auto ring = 0; ring <= size_; ++ring)
                for (auto y = 0; y * 2 <= ring; ++y) places_.push_back({ring - y, y});
        }
        else
        {
            for (auto y = 0; y < size_; ++y)
                for (auto x = 0; x < size_; ++x) places_.push_back({x, y});
        }
        count_ = static_cast<std::uint32_t>(places_.size());
    }
    // Without the cells around the picture.
    auto count() const -> std::uint32_t { return count_; }
    auto all() const -> std::uint32_t { return static_cast<std::uint32_t>(places_.size()); }
    // The cell so many cells beside another. One outside of the picture that keeps its start is added to the list.
    auto beside(std::uint32_t cell, int x, int y) -> std::uint32_t
    {
        x += places_[cell].first;
        y += places_[cell].second;
        if (sixFold_)
        {
            // The distances along the three axes; the largest is the sum of the others.
            int part[3]{std::abs(x), std::abs(y), std::abs(x + y)};
            std::sort(part, part + 3);
            if (part[2] <= size_) return static_cast<std::uint32_t>((part[2] + 1) * (part[2] + 1) / 4 + part[0]);
            return outside(part[1], part[0]);
        }
        if (x >= 0 && x < size_ && y >= 0 && y < size_) return static_cast<std::uint32_t>(y * size_ + x);
        if (keepsStart_) return outside(x, y);
        const auto wrap = [&](int at) { return (at % size_ + size_) % size_; };
        return static_cast<std::uint32_t>(wrap(y) * size_ + wrap(x));
    }
    auto uv(std::uint32_t cell) const -> float2
    {
        const auto [x, y] = places_[cell];
        const auto size = static_cast<float>(size_);
        if (!sixFold_) return {(static_cast<float>(x) + 0.5f) / size, (static_cast<float>(y) + 0.5f) / size};
        // The picture reaches from tip to tip, and V goes down.
        return {0.5f + (static_cast<float>(x) + static_cast<float>(y) * 0.5f) / (size * 2.0f), 0.5f - static_cast<float>(y) * 0.866025404f / (size * 2.0f)};
    }

private:
    auto outside(int x, int y) -> std::uint32_t
    {
        const auto [found, added] = outside_.try_emplace({x, y}, static_cast<std::uint32_t>(places_.size()));
        if (added) places_.push_back({x, y});
        return found->second;
    }
    int size_;
    bool sixFold_, keepsStart_;
    std::uint32_t count_ = 0;
    std::vector<std::pair<int, int>> places_;
    std::map<std::pair<int, int>, std::uint32_t> outside_;
};

class RepeatRun final
{
public:
    // Both programs are checked. `next` may have PixelOperation::LastPicture.
    RepeatRun(const LiberaProceduralPixelProgram& next, const float* rows, std::uint32_t rowCount, RepeatCells& cells)
        : program_(next), rows_(rows), rowCount_(rowCount), cells_(cells), count_(cells.count()), blocks_((count_ + kBlock - 1) / kBlock)
    {
        read();
        lanes();
        place();
    }

    // `picture` has four lanes, each with a value for every cell of the picture and around it. Gives the steps that ran. Each of the
    // runs is a thread's own, made of the same program; which one calculates a block changes nothing.
    static auto run(std::vector<std::unique_ptr<RepeatRun>>& runs, std::uint32_t cells, std::vector<float> (&picture)[4], std::uint32_t steps, const volatile std::uint32_t& stop) -> std::uint32_t
    {
        const auto blocks = runs[0]->blocks_, count = static_cast<std::uint32_t>(runs.size());
        std::vector<float> other[4];
        for (auto lane = 0; lane < 4; ++lane) { picture[lane].resize(cells + kBlock); other[lane] = picture[lane]; }
        for (auto& run : runs)
            for (auto lane = 0; lane < 4; ++lane) { run->from_[lane] = picture[lane].data(); run->to_[lane] = other[lane].data(); }
        auto changed = std::vector<std::uint8_t>(blocks, 1), next = std::vector<std::uint8_t>(blocks);
        auto ran = 0u;
        auto ends = steps == 0 || stop == kStop;
        std::atomic<std::uint32_t> due{0}, arrived{0}, round{0};
        const auto work = [&](RepeatRun& run) {
            run.still();
            while (!ends)
            {
                for (auto block = due.fetch_add(1); block < blocks; block = due.fetch_add(1))
                {
                    const auto& sees = run.sees_[block];
                    // Both pictures have the same values in a block that has not changed.
                    next[block] = std::any_of(sees.begin(), sees.end(), [&](std::uint32_t seen) { return changed[seen] != 0; }) && run.calculate(block);
                }
                const auto mine = round.load();
                if (arrived.fetch_add(1) + 1 == count)
                {
                    // The last one to come prepares the next step for all.
                    changed.swap(next);
                    ends = ++ran == steps || stop == kStop || std::none_of(changed.begin(), changed.end(), [](std::uint8_t is) { return is != 0; });
                    due = arrived = 0;
                    round = mine + 1;
                }
                else for (auto turns = 0; round.load() == mine; ++turns) if (turns > 4000) std::this_thread::yield();
                for (auto lane = 0; lane < 4; ++lane) std::swap(run.from_[lane], run.to_[lane]);
            }
        };
        auto threads = std::vector<std::thread>{};
        for (auto n = 1u; n < count; ++n) threads.emplace_back(work, std::ref(*runs[n]));
        work(*runs[0]);
        for (auto& thread : threads) thread.join();
        for (auto lane = 0; lane < 4; ++lane)
            if (runs[0]->from_[lane] != picture[lane].data()) picture[lane].swap(other[lane]);
        return ran;
    }

    static constexpr std::uint32_t kStop = 0xffffffffu; // in outSteps: the caller wants no more

private:
    static constexpr std::uint32_t kBlock = 256; // a multiple of 4
    static constexpr std::uint8_t kAll = 15;
    using Op = procedural::PixelOperation;
    using Shared = procedural::SharedPixelOperation;
    static constexpr auto number(Op value) -> std::uint32_t { return static_cast<std::uint32_t>(value); }
    static constexpr auto number(Shared value) -> std::uint32_t { return static_cast<std::uint32_t>(value); }

    // What an input reads: an earlier step, the UV, a constant row, or nothing (0).
    enum class From { None, Step, Uv, Row };
    struct Input final { From from = From::None; std::uint32_t index = 0; };
    struct Item final
    {
        std::uint32_t operation = 0, table = 0, variant = 0;
        Input inputs[4];
        bool unit = false;    // the result is limited to 0..1
        bool moves = false;   // depends on the last picture
        bool same = false;    // one number in all four lanes
        bool plain = false;   // has a loop of its own below
        bool through = false; // only picks lanes that others made: who reads it reads those
        std::uint8_t needed = 0;
        std::int8_t pick[4]{-1, -1, -1, -1}; // Swizzle, Compose and Output Channels: the lane of the input, or -1 for `other`
        std::uint8_t of[4]{};                // and which input
        float other[4]{};
        std::vector<std::uint32_t> beside;   // Last Picture: the cell for each cell; empty for the cell itself
        const float* in[4][4]{};             // by input and lane: the values of a block, or of all cells if `whole`
        bool whole[4][4]{};
        float* out[4]{};                     // the same for the result, which has all cells if nothing moves
    };

    auto constant(std::uint32_t row) const -> const float* { return rows_ + (std::size_t{program_.stepCount} * 2 + row) * 4; }

    void read()
    {
        auto written = std::vector<Input>(256);
        written[0] = {From::Uv, 0};
        const auto input = [&](float source) -> Input {
            const auto at = static_cast<std::int32_t>(source);
            return at == procedural::kPixelNoInput ? Input{} : at < 0 ? Input{From::Row, static_cast<std::uint32_t>(-1 - at)} : written[static_cast<std::size_t>(at)];
        };
        items_.reserve(program_.stepCount);
        for (auto n = 0u; n < program_.stepCount; ++n)
        {
            const auto* row = rows_ + std::size_t{n} * 8;
            auto item = Item{};
            item.operation = static_cast<std::uint32_t>(row[0]);
            item.table = static_cast<std::uint32_t>(row[6]);
            item.variant = static_cast<std::uint32_t>(row[7]);
            const auto to = static_cast<std::uint32_t>(row[1]);
            item.unit = to >= procedural::kPixelSaturate;
            item.moves = item.operation == number(Op::LastPicture);
            for (auto k = 0; k < 4; ++k)
            {
                item.inputs[k] = input(row[2 + k]);
                item.moves = item.moves || (item.inputs[k].from == From::Step && items_[item.inputs[k].index].moves);
            }
            understand(item);
            items_.push_back(std::move(item));
            written[to & 255u] = {From::Step, n};
        }
        output_ = input(static_cast<float>(program_.output));
    }

    auto isSame(const Input& input) const -> bool
    {
        if (input.from == From::Step) return items_[input.index].same;
        if (input.from == From::Uv) return false;
        if (input.from == From::None) return true;
        const auto* row = constant(input.index);
        return std::memcmp(row, row + 1, 12) == 0;
    }
    // A number that a sum or a product with a register cannot make infinite.
    auto isSmall(const Input& input) const -> bool
    {
        if (input.from != From::Row) return true;
        const auto* row = constant(input.index);
        return std::all_of(row, row + 4, [](float value) { return std::abs(value) <= 1e15f; });
    }

    void understand(Item& item) const
    {
        const auto pick = [&](const float* lanes, const float* other, bool oneInput) {
            for (auto lane = 0; lane < 4; ++lane)
            {
                item.of[lane] = static_cast<std::uint8_t>(oneInput ? 0 : lane);
                item.pick[lane] = lanes[lane] < 0 ? std::int8_t{-1} : static_cast<std::int8_t>(lanes[lane]);
                item.other[lane] = other ? other[lane] : 0.0f;
            }
            item.plain = true;
            item.same = oneInput && (isSame(item.inputs[0]) || (item.pick[0] == item.pick[1] && item.pick[1] == item.pick[2] && item.pick[2] == item.pick[3]));
        };
        constexpr float kLbFirst[4]{0, 0, 0, 0};
        if (item.operation == number(Op::LastPicture)) { item.plain = true; return; }
        if (item.operation == number(Op::Swizzle) && item.inputs[1].from == From::Row) return pick(constant(item.inputs[1].index), nullptr, true);
        if (item.operation == number(Op::Compose))
        {
            pick(kLbFirst, nullptr, false);
            for (auto lane = 0; lane < 4; ++lane) if (item.inputs[lane].from == From::None) item.pick[lane] = -1;
            return;
        }
        if (item.operation == number(Op::OutputChannels)) return pick(constant(item.table), constant(item.table + 1), false);
        if (item.operation >= number(Op::PixelSize)) return;
        // The others work lane by lane.
        item.same = true;
        for (const auto& input : item.inputs) item.same = item.same && isSame(input);
        switch (static_cast<Shared>(item.operation))
        {
        case Shared::Add: case Shared::Subtract: case Shared::Multiply: case Shared::Min: case Shared::Max: case Shared::Clamp:
        case Shared::Saturate: case Shared::Abs: case Shared::Less: case Shared::GreaterThan:
            item.plain = true;
            for (const auto& input : item.inputs) item.plain = item.plain && isSmall(input);
            break;
        default: break;
        }
    }

    void need(const Input& input, std::uint8_t lanes)
    {
        if (input.from == From::Step) items_[input.index].needed |= items_[input.index].same && lanes ? std::uint8_t{1} : lanes;
    }
    // From the result backwards: the lanes that somebody reads.
    void lanes()
    {
        need(output_, kAll);
        for (auto n = items_.size(); n-- > 0;)
        {
            auto& item = items_[n];
            if (!item.needed) continue;
            if (!item.plain) item.needed = item.same ? 1 : kAll;
            if (item.operation == number(Op::LastPicture)) continue;
            if (item.operation == number(Op::Swizzle) || item.operation == number(Op::Compose) || item.operation == number(Op::OutputChannels))
            {
                if (item.plain)
                {
                    for (auto lane = 0; lane < 4; ++lane)
                        if ((item.needed >> lane & 1) && item.pick[lane] >= 0) need(item.inputs[item.of[lane]], static_cast<std::uint8_t>(1 << item.pick[lane]));
                    continue;
                }
            }
            for (const auto& input : item.inputs) need(input, item.plain || item.same ? item.needed : kAll);
        }
    }

    // One lane of an input, for every cell or for the cells of a block.
    auto lane(const Input& input, int lane, bool& whole) -> const float*
    {
        whole = false;
        if (input.from == From::None) return zero_;
        if (input.from == From::Uv) { whole = true; return uv_[lane].data(); }
        if (input.from == From::Row)
        {
            auto& row = constants_[input.index * 4 + static_cast<std::uint32_t>(lane)];
            if (row.empty()) row.assign(kBlock, constant(input.index)[lane]);
            return row.data();
        }
        const auto& item = items_[input.index];
        const auto k = item.same ? 0 : lane;
        if (item.through)
        {
            if (item.pick[k] >= 0) return this->lane(item.inputs[item.of[k]], item.pick[k], whole);
            auto& other = others_[input.index * 4 + static_cast<std::uint32_t>(k)];
            if (other.empty()) other.assign(kBlock, item.other[k]);
            return other.data();
        }
        whole = !item.moves;
        return item.out[k];
    }
    // A result that is already there within the limits of a register.
    auto isThrough(const Item& item) const -> bool
    {
        if (!picks(item) || item.unit) return false;
        for (auto lane = 0; lane < 4; ++lane)
        {
            if (!(item.needed >> lane & 1)) continue;
            if (item.pick[lane] >= 0 ? item.inputs[item.of[lane]].from != From::Step : !(std::abs(item.other[lane]) <= 65504.0f)) return false;
        }
        return true;
    }
    static auto picks(const Item& item) -> bool
    { return item.plain && (item.operation == number(Op::Swizzle) || item.operation == number(Op::Compose) || item.operation == number(Op::OutputChannels)); }

    void place()
    {
        const auto padded = std::size_t{blocks_} * kBlock;
        sees_.resize(blocks_);
        for (auto block = 0u; block < blocks_; ++block) sees_[block].push_back(block);
        for (auto& item : items_)
        {
            if (!item.needed || item.operation != number(Op::LastPicture)) continue;
            const auto* offset = constant(item.inputs[0].index);
            const auto x = static_cast<int>(offset[0]), y = static_cast<int>(offset[1]);
            if (x == 0 && y == 0) continue;
            item.beside.resize(count_);
            for (auto cell = 0u; cell < count_; ++cell)
            {
                const auto from = item.beside[cell] = cells_.beside(cell, x, y);
                auto& seen = sees_[cell / kBlock];
                if (from < count_ && std::find(seen.begin(), seen.end(), from / kBlock) == seen.end()) seen.push_back(from / kBlock);
            }
        }
        for (auto lane = 0; lane < 4; ++lane) uv_[lane].assign(padded, lane == 3 ? 1.0f : 0.0f);
        for (auto cell = 0u; cell < count_; ++cell)
        {
            const auto uv = cells_.uv(cell);
            uv_[0][cell] = uv.x;
            uv_[1][cell] = uv.y;
        }
        constants_.resize(std::size_t{program_.constantRows} * 4);
        others_.resize(items_.size() * 4);
        for (auto& item : items_) item.through = item.needed && isThrough(item);
        // The last step that reads each lane of a step, through those that only pick.
        const auto count = static_cast<std::uint32_t>(items_.size());
        auto until = std::vector<std::uint32_t>(std::size_t{count} * 4);
        const auto reads = [&](Input input, int k, std::uint32_t reader) {
            while (input.from == From::Step)
            {
                const auto& item = items_[input.index];
                k = item.same ? 0 : k;
                if (!item.through) { until[std::size_t{input.index} * 4 + static_cast<std::size_t>(k)] = reader; return; }
                if (item.pick[k] < 0) return;
                input = item.inputs[item.of[k]];
                k = item.pick[k];
            }
        };
        const auto inputs = [&](const Item& item, const auto& visit) {
            if (!item.needed || item.through || item.operation == number(Op::LastPicture)) return;
            for (auto n = 0; n < 4; ++n)
                for (auto k = 0; k < 4; ++k)
                {
                    // For those that pick, input 0 of lane k is what lane k takes.
                    if (picks(item)) { if (n == 0 && (item.needed >> k & 1) && item.pick[k] >= 0) visit(n, k, item.inputs[item.of[k]], item.pick[k]); }
                    else if ((!item.plain || (item.needed >> k & 1)) && (!item.same || k == 0)) visit(n, k, item.inputs[n], k);
                }
        };
        for (auto n = 0u; n < count; ++n) inputs(items_[n], [&](int, int, const Input& input, int k) { reads(input, k, n); });
        for (auto k = 0; k < 4; ++k) reads(output_, k, count);
        // Steps share the buffers of a block: one is free again after the step that reads it last.
        auto free = std::vector<float*>{};
        auto ends = std::vector<std::vector<float*>>(std::size_t{count} + 1);
        for (auto n = 0u; n < count; ++n)
        {
            auto& item = items_[n];
            if (!item.needed || item.through) continue;
            inputs(item, [&](int input, int k, const Input& from, int of) { item.in[input][k] = lane(from, of, item.whole[input][k]); });
            for (auto k = 0; k < 4; ++k)
            {
                if (!(item.needed >> k & 1)) continue;
                if (item.moves && !free.empty()) { item.out[k] = free.back(); free.pop_back(); }
                else { buffers_.emplace_back(item.moves ? kBlock : padded); item.out[k] = buffers_.back().data(); }
                if (item.moves) ends[std::max(until[std::size_t{n} * 4 + static_cast<std::size_t>(k)], n)].push_back(item.out[k]);
            }
            free.insert(free.end(), ends[n].begin(), ends[n].end());
        }
        for (auto k = 0; k < 4; ++k) result_[k] = lane(output_, k, resultWhole_[k]);
    }

    // What does not depend on the last picture, for all cells.
    void still()
    {
        for (auto& item : items_)
            if (item.needed && !item.through && !item.moves)
                for (auto block = 0u; block < blocks_; ++block) perform(item, block);
    }

    template <typename Kernel> void loop(Item& item, std::uint32_t at, float* const (&out)[4], Kernel kernel)
    {
        const auto low = Float4::all(item.unit ? 0.0f : -65504.0f), high = Float4::all(item.unit ? 1.0f : 65504.0f);
        for (auto lane = 0; lane < (item.same ? 1 : 4); ++lane)
        {
            if (!(item.needed >> lane & 1)) continue;
            const float* in[3];
            for (auto n = 0; n < 3; ++n) in[n] = item.in[n][lane] + (item.whole[n][lane] ? at : 0);
            for (auto i = 0u; i < kBlock; i += 4)
                Float4::lower(Float4::higher(kernel(Float4::load(in[0] + i), Float4::load(in[1] + i), Float4::load(in[2] + i)), low), high).store(out[lane] + i);
        }
    }

    void perform(Item& item, std::uint32_t block)
    {
        const auto at = block * kBlock, cells = std::min(kBlock, count_ - at);
        float* const out[4]{output(item, 0, at), output(item, 1, at), output(item, 2, at), output(item, 3, at)};
        if (item.operation == number(Op::LastPicture))
        {
            for (auto lane = 0; lane < 4; ++lane)
            {
                if (!(item.needed >> lane & 1)) continue;
                const auto* from = from_[lane];
                if (item.beside.empty()) std::memcpy(out[lane], from + at, cells * sizeof(float));
                else
                {
                    const auto* beside = item.beside.data() + at;
                    for (auto i = 0u; i < cells; ++i) out[lane][i] = from[beside[i]];
                }
            }
            return limit(item, out, cells);
        }
        if (!item.plain) return each(item, at, cells, out);
        switch (static_cast<Shared>(item.operation))
        {
        // The same operations as PixelMaths; PixelRepeatTests.cpp compares their bits.
        case Shared::Add: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return a + b; });
        case Shared::Subtract: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return a - b; });
        case Shared::Multiply: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return a * b; });
        case Shared::Min: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return Float4::lower(a, b); });
        case Shared::Max: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return Float4::higher(a, b); });
        case Shared::Clamp: return loop(item, at, out, [](Float4 a, Float4 b, Float4 c) { return Float4::lower(Float4::higher(a, b), c); });
        case Shared::Saturate: return loop(item, at, out, [](Float4 a, Float4, Float4) { return Float4::lower(Float4::higher(a, Float4::all(0.0f)), Float4::all(1.0f)); });
        case Shared::Abs: return loop(item, at, out, [](Float4 a, Float4, Float4) { return a.magnitude(); });
        case Shared::Less: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return Float4::less(a, b); });
        case Shared::GreaterThan: return loop(item, at, out, [](Float4 a, Float4 b, Float4) { return Float4::less(b, a); });
        default: break;
        }
        for (auto lane = 0; lane < 4; ++lane)
        {
            if (!(item.needed >> lane & 1)) continue;
            if (item.pick[lane] >= 0) std::memcpy(out[lane], item.in[0][lane] + (item.whole[0][lane] ? at : 0), kBlock * sizeof(float));
            else std::fill_n(out[lane], kBlock, item.other[lane]);
        }
        limit(item, out, cells);
    }

    // Any other operation: the shaders' own text, cell by cell.
    void each(Item& item, std::uint32_t at, std::uint32_t cells, float* const (&out)[4])
    {
        auto context = pixel_shader::PixelContext{program_, rows_, rowCount_, 0.0f, nullptr, nullptr, nullptr, 0};
        const auto size = 1.0f / static_cast<float>(program_.resolution);
        for (auto i = 0u; i < cells; ++i)
        {
            float4 in[4];
            for (auto n = 0; n < 4; ++n)
            {
                const auto value = [&](int k) { const auto from = item.same ? 0 : k; return item.in[n][from][(item.whole[n][from] ? at : 0) + i]; };
                in[n] = {value(0), value(1), value(2), value(3)};
            }
            auto v = item.operation < number(Op::PixelSize)
                ? pixel_shader::PixelMaths(item.operation, in[0], in[1], in[2], in[3])
                : pixel_shader::PixelImage(item.operation, item.variant, item.table, program_.stepCount * 2, in[0], in[1], in[2], in[3], float2{size, size}, float4{1.0f, 0.0f, 0.0f, 1.0f}, {}, context);
            if (!pixel_shader::PixelFinite(v)) v = {};
            v = clamp(v, splatfloat4(item.unit ? 0.0f : -65504.0f), splatfloat4(item.unit ? 1.0f : 65504.0f));
            const float values[4]{v.x, v.y, v.z, v.w};
            for (auto lane = 0; lane < 4; ++lane) if (item.needed >> lane & 1) out[lane][i] = values[lane];
        }
    }

    static auto output(const Item& item, int lane, std::uint32_t at) -> float* { return item.out[lane] ? item.out[lane] + (item.moves ? 0 : at) : nullptr; }

    static void limit(const Item& item, float* const (&out)[4], std::uint32_t cells)
    {
        const auto low = item.unit ? 0.0f : -65504.0f, high = item.unit ? 1.0f : 65504.0f;
        for (auto lane = 0; lane < 4; ++lane)
            if (item.needed >> lane & 1)
                for (auto i = 0u; i < cells; i += 4) Float4::lower(Float4::higher(Float4::load(out[lane] + i), Float4::all(low)), Float4::all(high)).store(out[lane] + i);
    }

    // Whether a cell of the block has another value than before.
    auto calculate(std::uint32_t block) -> bool
    {
        for (auto& item : items_) if (item.needed && !item.through && item.moves) perform(item, block);
        const auto at = block * kBlock, cells = std::min(kBlock, count_ - at);
        auto changed = false;
        for (auto lane = 0; lane < 4; ++lane)
        {
            const auto* values = result_[lane] + (resultWhole_[lane] ? at : 0);
            changed = changed || std::memcmp(values, from_[lane] + at, cells * sizeof(float)) != 0;
            std::memcpy(to_[lane] + at, values, cells * sizeof(float));
        }
        return changed;
    }

    LiberaProceduralPixelProgram program_;
    const float* rows_;
    std::uint32_t rowCount_;
    RepeatCells& cells_;
    std::uint32_t count_, blocks_;
    std::vector<Item> items_;
    Input output_;
    const float* result_[4]{};
    bool resultWhole_[4]{};
    std::vector<std::vector<std::uint32_t>> sees_; // by block: the blocks that it reads
    std::vector<float> uv_[4];
    std::vector<std::vector<float>> constants_, others_;
    std::vector<std::vector<float>> buffers_;
    float* from_[4]{};
    float* to_[4]{};
    float zero_[kBlock]{};
};

auto repeat(const LiberaProceduralPixelProgram& start, const float* startRows, std::uint32_t startCount, const LiberaProceduralPixelProgram& next, const float* nextRows,
    std::uint32_t nextCount, std::uint32_t size, bool sixFold, bool keepsStart, std::uint32_t steps, std::uint32_t threads, float* rgba, std::uint32_t& ran) -> LiberaResult
{
    auto cells = RepeatCells{size, sixFold, keepsStart};
    // A pixel of these programs is a cell.
    auto first = start, step = next;
    first.resolution = step.resolution = sixFold ? size * 2 : size;
    // More threads than blocks have nothing to do. All of them ask for the same cells around the picture, so those are there after the first.
    auto runs = std::vector<std::unique_ptr<RepeatRun>>{};
    for (auto n = 0u; n < std::clamp(threads, 1u, std::min(64u, (cells.count() + 255) / 256)); ++n) runs.push_back(std::make_unique<RepeatRun>(step, nextRows, nextCount, cells));
    std::vector<float> picture[4];
    for (auto& lane : picture) lane.resize(cells.all());
    for (auto cell = 0u; cell < cells.all(); ++cell)
    {
        const auto uv = cells.uv(cell);
        float value[4]{};
        const auto result = interpret(first, startRows, startCount, uv.x, uv.y, 0.0f, nullptr, nullptr, nullptr, nullptr, 0, value);
        if (result != LIBERA_OK) return result;
        for (auto lane = 0; lane < 4; ++lane) picture[lane][cell] = std::clamp(std::isfinite(value[lane]) ? value[lane] : 0.0f, -65504.0f, 65504.0f);
    }
    const auto done = RepeatRun::run(runs, cells.all(), picture, steps, ran);
    if (static_cast<const volatile std::uint32_t&>(ran) == RepeatRun::kStop) return LIBERA_NOT_READY;
    ran = done;
    for (auto cell = 0u; cell < cells.count(); ++cell)
        for (auto lane = 0; lane < 4; ++lane) rgba[std::size_t{cell} * 4 + lane] = picture[lane][cell];
    return LIBERA_OK;
}
} // namespace liberafx::procedural_pixel_detail
