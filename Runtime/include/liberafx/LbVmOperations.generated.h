// Generated from Assets/Vm/Operations.json by Tools/Write-VmOperations.py. DO NOT EDIT.
#pragma once

#include <cstdint>

namespace liberafx::vm {

enum class LbVmType : std::uint8_t {
    None = 0,
    Float = 1,
    Float2 = 2,
    Float3 = 3,
    Float4 = 4,
    Int32 = 5,
    Matrix3x3 = 6,
    Matrix3x4 = 7,
    Matrix4x4 = 8,
};

inline constexpr std::uint8_t kLbVmTypeCount = 9;
inline constexpr std::uint8_t kLbVmTypeWords[kLbVmTypeCount] = {0, 1, 2, 3, 4, 1, 9, 12, 16};

enum class LbVmOp : std::uint16_t {
    None = 0,
    AddF1 = 1,
    AddF2 = 2,
    AddF3 = 3,
    AddF4 = 4,
    AddI32 = 5,
    SubtractF1 = 6,
    SubtractF2 = 7,
    SubtractF3 = 8,
    SubtractF4 = 9,
    SubtractI32 = 10,
    MultiplyF1 = 11,
    MultiplyF2 = 12,
    MultiplyF3 = 13,
    MultiplyF4 = 14,
    MultiplyF2F1 = 15,
    MultiplyF3F1 = 16,
    MultiplyF4F1 = 17,
    MultiplyI32 = 18,
    DivideF1 = 19,
    DivideF2 = 20,
    DivideF3 = 21,
    DivideF4 = 22,
    DivideF2F1 = 23,
    DivideF3F1 = 24,
    DivideF4F1 = 25,
    DivideI32 = 26,
    MatrixMultiplyM33 = 27,
    MatrixMultiplyM34 = 28,
    MatrixMultiplyM44 = 29,
    TransformM33 = 30,
    TransformPointM34 = 31,
    TransformPointM44 = 32,
    TransformDirectionM34 = 33,
    TransformDirectionM44 = 34,
    InverseM33 = 35,
    InverseM34 = 36,
    InverseM44 = 37,
    ToMatrix4x4M34 = 38,
    ToMatrix3x4M33 = 39,
    ToMatrix3x3M34 = 40,
    ToMatrix3x4M44 = 41,
    ComposeTransform = 42,
    DecomposeM34 = 43,
    DecomposeM44 = 44,
    QuaternionNormalize = 45,
    QuaternionConjugate = 46,
    QuaternionInverse = 47,
    QuaternionMultiply = 48,
    QuaternionFromEuler = 49,
    QuaternionToEuler = 50,
    QuaternionAxisAngle = 51,
    QuaternionSlerp = 52,
    QuaternionRotateVector = 53,
    QuaternionToMatrix = 54,
    Sin = 55,
    Cos = 56,
    Tan = 57,
    Asin = 58,
    Acos = 59,
    Atan = 60,
    Exp = 61,
    Exp2 = 62,
    Log = 63,
    Log2 = 64,
    Log10 = 65,
    Sqrt = 66,
    Cbrt = 67,
    Atan2 = 68,
    Pow = 69,
    Hypot = 70,
};

inline constexpr std::uint16_t kLbVmOpCount = 71;
inline constexpr std::uint8_t kLbVmMaxInputs = 4;
inline constexpr std::uint8_t kLbVmMaxOutputs = 4;

// Outputs live in one result record: output i starts at outputOffsets[i] words.
struct LbVmOperationInfo final {
    const char* id;
    const char* operation;
    std::uint8_t inputCount;
    LbVmType inputs[kLbVmMaxInputs];
    std::uint8_t outputCount;
    LbVmType outputs[kLbVmMaxOutputs];
    std::uint8_t outputOffsets[kLbVmMaxOutputs];
    const char* outputNames[kLbVmMaxOutputs];
    std::uint8_t inputWords;
    std::uint8_t resultWords;
    bool batch;
};

inline constexpr LbVmOperationInfo kLbVmOperations[kLbVmOpCount] = {
    {"None", "", 0, {}, 0, {}, {}, {}, 0, 0, false},
    {"AddF1", "Add", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"AddF2", "Add", 2, {LbVmType::Float2, LbVmType::Float2, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 2, true},
    {"AddF3", "Add", 2, {LbVmType::Float3, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 6, 3, true},
    {"AddF4", "Add", 2, {LbVmType::Float4, LbVmType::Float4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 8, 4, true},
    {"AddI32", "Add", 2, {LbVmType::Int32, LbVmType::Int32, LbVmType::None, LbVmType::None}, 1, {LbVmType::Int32, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"SubtractF1", "Subtract", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"SubtractF2", "Subtract", 2, {LbVmType::Float2, LbVmType::Float2, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 2, true},
    {"SubtractF3", "Subtract", 2, {LbVmType::Float3, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 6, 3, true},
    {"SubtractF4", "Subtract", 2, {LbVmType::Float4, LbVmType::Float4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 8, 4, true},
    {"SubtractI32", "Subtract", 2, {LbVmType::Int32, LbVmType::Int32, LbVmType::None, LbVmType::None}, 1, {LbVmType::Int32, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"MultiplyF1", "Multiply", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"MultiplyF2", "Multiply", 2, {LbVmType::Float2, LbVmType::Float2, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 2, true},
    {"MultiplyF3", "Multiply", 2, {LbVmType::Float3, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 6, 3, true},
    {"MultiplyF4", "Multiply", 2, {LbVmType::Float4, LbVmType::Float4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 8, 4, true},
    {"MultiplyF2F1", "Multiply", 2, {LbVmType::Float2, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 3, 2, true},
    {"MultiplyF3F1", "Multiply", 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 3, true},
    {"MultiplyF4F1", "Multiply", 2, {LbVmType::Float4, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 5, 4, true},
    {"MultiplyI32", "Multiply", 2, {LbVmType::Int32, LbVmType::Int32, LbVmType::None, LbVmType::None}, 1, {LbVmType::Int32, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"DivideF1", "Divide", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"DivideF2", "Divide", 2, {LbVmType::Float2, LbVmType::Float2, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 2, true},
    {"DivideF3", "Divide", 2, {LbVmType::Float3, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 6, 3, true},
    {"DivideF4", "Divide", 2, {LbVmType::Float4, LbVmType::Float4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 8, 4, true},
    {"DivideF2F1", "Divide", 2, {LbVmType::Float2, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float2, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 3, 2, true},
    {"DivideF3F1", "Divide", 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 3, true},
    {"DivideF4F1", "Divide", 2, {LbVmType::Float4, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 5, 4, true},
    {"DivideI32", "Divide", 2, {LbVmType::Int32, LbVmType::Int32, LbVmType::None, LbVmType::None}, 1, {LbVmType::Int32, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"MatrixMultiplyM33", "MatrixMultiply", 2, {LbVmType::Matrix3x3, LbVmType::Matrix3x3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix3x3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 18, 9, true},
    {"MatrixMultiplyM34", "MatrixMultiply", 2, {LbVmType::Matrix3x4, LbVmType::Matrix3x4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 24, 12, true},
    {"MatrixMultiplyM44", "MatrixMultiply", 2, {LbVmType::Matrix4x4, LbVmType::Matrix4x4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix4x4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 32, 16, true},
    {"TransformM33", "TransformPoint", 2, {LbVmType::Matrix3x3, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 12, 3, true},
    {"TransformPointM34", "TransformPoint", 2, {LbVmType::Matrix3x4, LbVmType::Float3, LbVmType::None, LbVmType::None}, 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 3, 0, 0}, {"value", "w", nullptr, nullptr}, 15, 4, true},
    {"TransformPointM44", "TransformPoint", 2, {LbVmType::Matrix4x4, LbVmType::Float3, LbVmType::None, LbVmType::None}, 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 3, 0, 0}, {"value", "w", nullptr, nullptr}, 19, 4, true},
    {"TransformDirectionM34", "TransformDirection", 2, {LbVmType::Matrix3x4, LbVmType::Float3, LbVmType::None, LbVmType::None}, 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 3, 0, 0}, {"value", "w", nullptr, nullptr}, 15, 4, true},
    {"TransformDirectionM44", "TransformDirection", 2, {LbVmType::Matrix4x4, LbVmType::Float3, LbVmType::None, LbVmType::None}, 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 3, 0, 0}, {"value", "w", nullptr, nullptr}, 19, 4, true},
    {"InverseM33", "MatrixInverse", 1, {LbVmType::Matrix3x3, LbVmType::None, LbVmType::None, LbVmType::None}, 2, {LbVmType::Matrix3x3, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 9, 0, 0}, {"value", "valid", nullptr, nullptr}, 9, 10, true},
    {"InverseM34", "MatrixInverse", 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, 2, {LbVmType::Matrix3x4, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 12, 0, 0}, {"value", "valid", nullptr, nullptr}, 12, 13, true},
    {"InverseM44", "MatrixInverse", 1, {LbVmType::Matrix4x4, LbVmType::None, LbVmType::None, LbVmType::None}, 2, {LbVmType::Matrix4x4, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 16, 0, 0}, {"value", "valid", nullptr, nullptr}, 16, 17, true},
    {"ToMatrix4x4M34", "MatrixConvert", 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix4x4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 12, 16, true},
    {"ToMatrix3x4M33", "MatrixConvert", 1, {LbVmType::Matrix3x3, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 9, 12, true},
    {"ToMatrix3x3M34", "MatrixConvert", 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix3x3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 12, 9, true},
    {"ToMatrix3x4M44", "MatrixConvert", 1, {LbVmType::Matrix4x4, LbVmType::None, LbVmType::None, LbVmType::None}, 2, {LbVmType::Matrix3x4, LbVmType::Float, LbVmType::None, LbVmType::None}, {0, 12, 0, 0}, {"value", "valid", nullptr, nullptr}, 16, 13, true},
    {"ComposeTransform", "Transform", 4, {LbVmType::Float3, LbVmType::Float3, LbVmType::Float3, LbVmType::Int32}, 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 10, 12, true},
    {"DecomposeM34", "DecomposeTransform", 1, {LbVmType::Matrix3x4, LbVmType::None, LbVmType::None, LbVmType::None}, 4, {LbVmType::Float3, LbVmType::Float3, LbVmType::Float3, LbVmType::Float}, {0, 4, 8, 11}, {"position", "rotation", "scale", "valid"}, 12, 12, true},
    {"DecomposeM44", "DecomposeTransform", 1, {LbVmType::Matrix4x4, LbVmType::None, LbVmType::None, LbVmType::None}, 4, {LbVmType::Float3, LbVmType::Float3, LbVmType::Float3, LbVmType::Float}, {0, 4, 8, 11}, {"position", "rotation", "scale", "valid"}, 16, 12, true},
    {"QuaternionNormalize", "Quaternion", 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 4, true},
    {"QuaternionConjugate", "Quaternion", 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 4, true},
    {"QuaternionInverse", "Quaternion", 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 4, true},
    {"QuaternionMultiply", "Quaternion", 2, {LbVmType::Float4, LbVmType::Float4, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 8, 4, true},
    {"QuaternionFromEuler", "Quaternion", 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 3, 4, true},
    {"QuaternionToEuler", "Quaternion", 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 3, true},
    {"QuaternionAxisAngle", "Quaternion", 2, {LbVmType::Float3, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 4, true},
    {"QuaternionSlerp", "Quaternion", 3, {LbVmType::Float4, LbVmType::Float4, LbVmType::Float, LbVmType::None}, 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 9, 4, true},
    {"QuaternionRotateVector", "Quaternion", 2, {LbVmType::Float4, LbVmType::Float3, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 7, 3, true},
    {"QuaternionToMatrix", "Quaternion", 1, {LbVmType::Float4, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Matrix3x3, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 4, 9, true},
    {"Sin", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Cos", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Tan", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Asin", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Acos", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Atan", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Exp", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Exp2", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Log", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Log2", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Log10", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Sqrt", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Cbrt", "Function", 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 1, 1, true},
    {"Atan2", "Function", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"Pow", "Function", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
    {"Hypot", "Function", 2, {LbVmType::Float, LbVmType::Float, LbVmType::None, LbVmType::None}, 1, {LbVmType::Float, LbVmType::None, LbVmType::None, LbVmType::None}, {0, 0, 0, 0}, {"value", nullptr, nullptr, nullptr}, 2, 1, true},
};

} // namespace liberafx::vm
