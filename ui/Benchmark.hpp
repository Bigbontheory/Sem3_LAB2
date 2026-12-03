#pragma once

#include <filesystem>
#include <vector>

namespace student_benchmarks {

inline constexpr const char* operations[]{"Build ID index", "Find existing ID", "Find year range"};
inline constexpr const char* input_orders[]{"Ascending ID", "Descending ID", "Shuffled"};
inline constexpr const char* id_methods[]{"Hash table", "AVL tree"};
inline constexpr const char* year_methods[]{"Database index", "Linear scan"};

struct Result {
    const char* operation;
    const char* method;
    const char* input_order;
    int students;
    int operations_per_sample;
    int samples;
    double median_ns_per_operation;
};

std::vector<Result> run();
void write_csv(const std::filesystem::path& path, const std::vector<Result>& results);

} // namespace student_benchmarks
