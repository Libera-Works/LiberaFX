// #165 bones and sockets as points of this effect (docs/design/bones.md). Core has the rules of the list; this file finds
// the Skeleton3D, hands over the names of its bones and of the Node3D below it, and gives the transforms of the chosen
// ones in the owner's space before every advance.
#include "LiberaFxGodotPlayer.h"
#include "liberafx/Numbers.h"

#include <algorithm>
#include <godot_cpp/classes/bone_attachment3d.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/skeleton_modifier3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <set>

namespace liberafx::godot_adapter {
namespace {
// A name or skeleton that is missing may come later: it is looked for again after so many advances.
constexpr int kBoneSlotLookAgain = LIBERA_BONE_SLOT_LOOK_AGAIN_FRAMES;

std::string boneSlotText(const godot::String& text) { return std::string(text.utf8().get_data()); }

void boneSlotSkeletons(godot::Node& at, std::vector<godot::Skeleton3D*>& out)
{
    if (auto* skeleton = godot::Object::cast_to<godot::Skeleton3D>(&at)) out.push_back(skeleton);
    for (auto child = 0; child < at.get_child_count(); ++child) boneSlotSkeletons(*at.get_child(child), out);
}

// The skeleton of a slot that names none. Null with `why` when there is none, or no way to tell which one.
godot::Skeleton3D* findBoneSlotSkeleton(const godot::Node& effect, std::string& why)
{
    for (auto* at = effect.get_parent(); at; at = at->get_parent())
        if (auto* skeleton = godot::Object::cast_to<godot::Skeleton3D>(at)) return skeleton;
    auto skeletons = std::vector<godot::Skeleton3D*>{};
    if (auto* parent = effect.get_parent()) boneSlotSkeletons(*parent, skeletons);
    if (skeletons.size() == 1) return skeletons[0];
    if (skeletons.empty()) {
        why = "no Skeleton3D was found. Place the effect below one, or next to it, or name it with \"skeleton\".";
        return nullptr;
    }
    why = "there is more than one Skeleton3D. Place the effect below one of them, or name it with \"skeleton\". There are: ";
    for (auto index = std::size_t{}; index < skeletons.size(); ++index)
        why += (index ? ", " : "") + boneSlotText(godot::String(effect.get_path_to(skeletons[index])));
    return nullptr;
}

// The nodes below the skeleton that can be a point: a BoneAttachment3D and what hangs on it. Not this effect.
void boneSlotNodes(const godot::Node& at, const godot::Node& effect, std::vector<godot::Node3D*>& out)
{
    for (auto child = 0; child < at.get_child_count(); ++child) {
        auto* node = at.get_child(child);
        if (node == &effect) continue;
        if (auto* placed = godot::Object::cast_to<godot::Node3D>(node)) out.push_back(placed);
        boneSlotNodes(*node, effect, out);
    }
}

// The bone that a node below the skeleton hangs on: that of the nearest attachment above it, or its own. -1: none.
int boneSlotBone(const godot::Node& node, const godot::Skeleton3D& skeleton)
{
    for (const auto* at = &node; at && at != &skeleton; at = at->get_parent())
        if (const auto* attachment = godot::Object::cast_to<godot::BoneAttachment3D>(at))
            return attachment->get_bone_idx() >= 0 ? static_cast<int>(attachment->get_bone_idx()) : static_cast<int>(skeleton.find_bone(attachment->get_bone_name()));
    return -1;
}

// #459: Godot moves an attachment only after the frame, so one that just follows its bone is placed from the pose of now.
// False when only the node itself has the result: a modifier (inverse kinematics) works on the skeleton, or the node is
// free of the attachment.
bool boneSlotPlace(const godot::Node3D& node, const godot::Skeleton3D& skeleton, godot::Transform3D& place)
{
    auto below = godot::Transform3D{};
    for (const auto* at = &node; at && !at->is_set_as_top_level(); at = godot::Object::cast_to<godot::Node3D>(at->get_parent())) {
        const auto* attachment = godot::Object::cast_to<godot::BoneAttachment3D>(at);
        if (!attachment) {
            if (at == &skeleton) return false;
            below = at->get_transform() * below;
            continue;
        }
        const auto bone = boneSlotBone(*attachment, skeleton);
        if (at->get_parent() != &skeleton || bone < 0 || attachment->get_override_pose() || attachment->get_use_external_skeleton()) return false;
        for (auto child = 0; child < skeleton.get_child_count(); ++child)
            if (const auto* modifier = godot::Object::cast_to<godot::SkeletonModifier3D>(skeleton.get_child(child)); modifier && modifier->is_active())
                return false;
        place = skeleton.get_global_transform() * skeleton.get_bone_global_pose(bone) * below;
        return true;
    }
    return false;
}

void putBoneSlotMatrix(const godot::Transform3D& value, float* out)
{
    for (auto row = 0; row < 3; ++row) {
        for (auto column = 0; column < 3; ++column) out[row * 4 + column] = static_cast<float>(value.basis.rows[row][column]);
        out[row * 4 + 3] = static_cast<float>(value.origin[row]);
    }
}
}

// This node leaves and enters the tree with everything above it, so the list stays right until then.
void LiberaFxEffect::findBoneAttachments()
{
    boneAttachments_.clear();
    for (auto* at = get_parent(); at; at = at->get_parent())
        if (godot::Object::cast_to<godot::BoneAttachment3D>(at)) boneAttachments_.insert(boneAttachments_.begin(), godot::ObjectID(at->get_instance_id()));
}

// A BoneAttachment3D follows its bone only at the end of the frame, after every _process: an effect on it would always step
// one frame behind the skeleton that is drawn, far from the hand in a fast swing (#287). So it follows here already. With a
// SkeletonModifier3D the pose of this frame is not complete yet, and the attachment keeps the last one.
void LiberaFxEffect::followBones() const
{
    for (const auto id : boneAttachments_) {
        auto* attachment = godot::Object::cast_to<godot::BoneAttachment3D>(godot::ObjectDB::get_instance(id));
        auto* skeleton = attachment ? attachment->get_skeleton() : nullptr;
        if (!skeleton || attachment->get_override_pose()) continue;
        auto modified = false;
        for (auto child = 0; child < skeleton->get_child_count() && !modified; ++child) {
            const auto* node = skeleton->get_child(child);
            modified = node->is_class("SkeletonModifier3D") && static_cast<bool>(node->get("active"));
        }
        if (!modified) attachment->on_skeleton_update();
    }
}

void LiberaFxEffect::set_bone_slot(const String& slot, const String& bones, const godot::NodePath& skeleton)
{
    // Not into the Dictionary that the caller of set_bone_slots may still hold.
    boneSlots_ = boneSlots_.duplicate();
    if (skeleton.is_empty()) boneSlots_[slot] = bones;
    else {
        auto entry = Dictionary{};
        entry["bones"] = bones;
        entry["skeleton"] = skeleton;
        boneSlots_[slot] = entry;
    }
}

Result LiberaFxEffect::publishBoneSlots(SpawnableHost& host) const
{
    if (!packageBoneSlotsRead_) {
        for (auto& [slot, list] : host.pointSetBoneLists()) packageBoneSlots_.emplace(slot, list);
        packageBoneSlotsRead_ = true;
    }
    if (boneSlots_.is_empty() && boneSlotStates_.empty() && packageBoneSlots_.empty()) return Result::Ok;
    auto bones = std::vector<std::uint32_t>{};
    auto message = std::string{};
    // The slots of this node, then those of the effect that it says nothing about. The effect's list counts for an empty one.
    // Read again only when they changed (#593): the caller of set_bone_slots may still write into its Dictionary.
    if (!boneSlotEntriesRead_ || !(boneSlots_ == boneSlotsRead_)) {
        boneSlotEntriesRead_ = false;
        auto& entries = boneSlotEntries_;
        entries.clear();
        auto kept = std::set<NameId>{};
        const auto slots = boneSlots_.keys();
        for (auto index = 0; index < slots.size(); ++index) {
            auto entry = BoneSlotEntry{{}, boneSlotText(slots[index]), {}, {}, {}};
            entry.id = sharedName(entry.slot);
            if (!entry.id || !kept.insert(entry.id).second) continue;
            const auto value = boneSlots_[slots[index]];
            if (value.get_type() == godot::Variant::DICTIONARY) {
                const auto from = Dictionary(value);
                entry.bones = boneSlotText(from.get("bones", ""));
                entry.skeleton = from.get("skeleton", godot::NodePath());
            } else entry.bones = boneSlotText(value);
            if (const auto own = packageBoneSlots_.find(entry.slot); entry.bones.empty() && own != packageBoneSlots_.end()) entry.bones = own->second;
            entry.skeletonPath = boneSlotText(godot::String(entry.skeleton));
            entries.push_back(std::move(entry));
        }
        for (const auto& [slot, list] : packageBoneSlots_)
            if (const auto id = sharedName(slot); id && !list.empty() && kept.insert(id).second) entries.push_back({id, slot, list, {}, {}});
        // A slot that left the node is empty from now on.
        for (auto state = boneSlotStates_.begin(); state != boneSlotStates_.end();) {
            if (kept.count(state->first)) { ++state; continue; }
            if (const auto result = host.setPointSetBones(sharedText(state->first), "", nullptr, 0, bones, message); result != Result::Ok) return result;
            state = boneSlotStates_.erase(state);
        }
        boneSlotsRead_ = boneSlots_.duplicate(true);
        boneSlotEntriesRead_ = true;
    }
    if (!is_inside_tree()) return Result::Ok;
    const auto toOwner = get_global_transform().affine_inverse();
    const auto parent = get_parent() ? godot::ObjectID(get_parent()->get_instance_id()) : godot::ObjectID();
    auto matrices = std::vector<float>{}, turned = std::vector<float>{}, rests = std::vector<float>{};
    for (const auto& [id, slot, list, pathText, path] : boneSlotEntries_) {
        auto& state = boneSlotStates_[id];
        auto* skeleton = godot::Object::cast_to<godot::Skeleton3D>(godot::ObjectDB::get_instance(state.skeleton));
        auto current = state.found && state.bones == list && state.skeletonPath == pathText && state.parent == parent &&
            (state.lookAgain == 0 || --state.lookAgain > 0) &&
            (skeleton ? skeleton->is_inside_tree() && skeleton->get_bone_count() == state.boneCount : state.points.empty());
        for (const auto& point : state.points) {
            if (!current || point.node.is_null()) continue;
            const auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(point.node));
            current = node && node->is_inside_tree();
        }
        if (!current) {
            auto why = std::string{};
            if (path.is_empty()) skeleton = findBoneSlotSkeleton(*this, why);
            else {
                skeleton = godot::Object::cast_to<godot::Skeleton3D>(get_node_or_null(path));
                if (!skeleton) why = "'" + pathText + "' is not a Skeleton3D.";
            }
            auto names = std::string{};
            auto points = std::vector<BoneSlotState::Point>{};
            if (skeleton) {
                auto known = std::set<std::string>{};
                for (auto bone = 0; bone < skeleton->get_bone_count(); ++bone) {
                    const auto name = boneSlotText(skeleton->get_bone_name(bone));
                    known.insert(name);
                    names.append(name).push_back('\0');
                    points.push_back({bone, godot::ObjectID()});
                }
                // An attachment often has the name of its bone: that name means the bone.
                auto nodes = std::vector<godot::Node3D*>{};
                boneSlotNodes(*skeleton, *this, nodes);
                for (auto* node : nodes) {
                    const auto name = boneSlotText(godot::String(node->get_name()));
                    if (known.count(name)) continue;
                    names.append(name).push_back('\0');
                    points.push_back({-1, godot::ObjectID(node->get_instance_id())});
                }
            }
            // Without a skeleton the slot is empty: its names are not missing, nobody looked for them.
            if (const auto result = host.setPointSetBones(slot.c_str(), skeleton ? list.c_str() : "", names.empty() ? nullptr : names.data(),
                    static_cast<std::uint32_t>(names.size()), bones, message); result != Result::Ok)
                return result;
            state.found = true;
            state.bones = list;
            state.skeletonPath = pathText;
            state.parent = parent;
            state.skeleton = skeleton ? godot::ObjectID(skeleton->get_instance_id()) : godot::ObjectID();
            state.boneCount = skeleton ? skeleton->get_bone_count() : 0;
            state.points.clear();
            state.lookAgain = skeleton ? 0 : kBoneSlotLookAgain;
            for (const auto bone : bones) {
                if (bone == bone_points::kLbMissingBone) state.lookAgain = kBoneSlotLookAgain;
                state.points.push_back(bone == bone_points::kLbMissingBone ? BoneSlotState::Point{} : points[bone]);
            }
            state.rests.clear();
            if (skeleton && host.pointSetBoneTurns(id))
                for (const auto& point : state.points) {
                    auto& rest = state.rests.emplace_back();
                    const auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(point.node));
                    rest.bone = node ? boneSlotBone(*node, *skeleton) : point.bone;
                    if (rest.bone >= 0) rest.pose = skeleton->get_bone_global_rest(rest.bone);
                    else if (node) rest.pose = skeleton->get_global_transform().affine_inverse() * node->get_global_transform();
                }
            const auto where = "LIBERA FX: " + boneSlotText(godot::String(get_path())) + ": bone slot '" + slot + "'";
            if (!message.empty())
                godot::UtilityFunctions::push_warning(godot::String::utf8((where + (skeleton ? " on " + boneSlotText(godot::String(skeleton->get_path())) : "") + ": " + message).c_str()));
            if (!why.empty() && why != state.saidNoSkeleton)
                godot::UtilityFunctions::push_warning(godot::String::utf8((where + " has no points: " + why).c_str()));
            state.saidNoSkeleton = why;
        }
        if (!skeleton || state.points.empty()) continue;
        matrices.assign(state.points.size() * 12, 0.0f);
        const auto turns = state.rests.size() == state.points.size();
        turned.assign(turns ? matrices.size() : 0, 0.0f);
        rests.assign(turns ? matrices.size() : 0, 0.0f);
        const auto fromSkeleton = toOwner * skeleton->get_global_transform();
        for (auto point = std::size_t{}; point < state.points.size(); ++point) {
            const auto& from = state.points[point];
            if (from.bone >= 0) putBoneSlotMatrix(fromSkeleton * skeleton->get_bone_global_pose(from.bone), &matrices[point * 12]);
            else if (const auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(from.node)))
            {
                auto place = godot::Transform3D{};
                putBoneSlotMatrix(toOwner * (boneSlotPlace(*node, *skeleton, place) ? place : node->get_global_transform()), &matrices[point * 12]);
            }
            if (!turns) continue;
            const auto& rest = state.rests[point];
            if (rest.bone >= 0) putBoneSlotMatrix(fromSkeleton * skeleton->get_bone_global_pose(rest.bone), &turned[point * 12]);
            else std::copy_n(&matrices[point * 12], 12, &turned[point * 12]);
            putBoneSlotMatrix(fromSkeleton * rest.pose, &rests[point * 12]);
        }
        if (const auto result = host.setPointSetBonePose(id, matrices.data(), static_cast<std::uint32_t>(state.points.size()),
                turns ? turned.data() : nullptr, turns ? rests.data() : nullptr);
            result != Result::Ok)
            return result;
    }
    return Result::Ok;
}
}
