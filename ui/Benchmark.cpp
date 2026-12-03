#include "Benchmark.hpp"
#include "database/StudentDatabase.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <locale>
#include <numeric>
#include <random>
#include <stdexcept>

namespace student_benchmarks {
namespace {

using Clock = std::chrono::steady_clock;
constexpr int sample_count = 5;
constexpr int first_year = 1980;
constexpr int year_count = 50;
using Times = std::array<double, sample_count>;

double elapsed_ns(Clock::time_point start) {
    return std::chrono::duration<double, std::nano>(Clock::now() - start).count();
}

double median_per_operation(Times times, int operations) {
    std::sort(times.begin(), times.end());
    return times[times.size() / 2] / operations;
}

struct Query {
    int first_year;
    int last_year;
};

struct Check {
    std::uint64_t count = 0;
    std::uint64_t id_sum = 0;

    void add(const Student& student) {
        ++count;
        id_sum += student.get_id();
    }

    bool operator==(const Check&) const = default;
};

DynamicArray<Student> scan_years(const std::vector<Student>& students, Query query) {
    DynamicArray<Student> result;
    for (const auto& student : students) {
        const int year = student.get_admission_year();
        if (year >= query.first_year && year <= query.last_year) {
            const int index = result.get_size();
            result.resize(index + 1);
            result[index] = student;
        }
    }
    return result;
}

template<typename Search>
std::pair<double, Check> measure_year_queries(const std::vector<Query>& queries, Search search) {
    double total_ns = 0;
    Check check;
    for (const auto query : queries) {
        const auto start = Clock::now();
        const auto result = search(query);
        total_ns += elapsed_ns(start);
        for (int i = 0; i < result.get_size(); ++i) {
            check.add(result[i]);
        }
    }
    return {total_ns, check};
}

template<typename Index>
void measure_id_index(const std::vector<Student>& students, const std::vector<int>& ids,
                      Times& build_times, Times& lookup_times, int sample) {
    const auto build_start = Clock::now();
    Index index;
    for (const auto& student : students) {
        index.insert(student.get_id(), student);
    }
    build_times[sample] = elapsed_ns(build_start);

    std::uint64_t id_sum = 0;
    const auto lookup_start = Clock::now();
    for (const int id : ids) {
        id_sum += index.get(id).get_id();
    }
    lookup_times[sample] = elapsed_ns(lookup_start);
    if (index.size() != static_cast<int>(students.size()) ||
        id_sum != std::accumulate(ids.begin(), ids.end(), std::uint64_t{0})) {
        throw std::runtime_error("ID benchmark returned incorrect results.");
    }
}

void measure_case(std::vector<Result>& results, const std::vector<Student>& students,
                  const std::vector<int>& ids, const std::vector<Query>& queries,
                  const char* order) {
    Times hash_build{}, avl_build{}, hash_lookup{}, avl_lookup{}, indexed_years{}, linear_years{};
    StudentDatabase database;
    for (const auto& student : students) {
        database.add(student);
    }
    const auto indexed_search = [&](Query query) {
        return database.find_by_admission_year_range(query.first_year, query.last_year);
    };
    const auto linear_search = [&](Query query) {
        return scan_years(students, query);
    };

    const auto hash_sample = [&](int sample) {
        measure_id_index<HashTable<int, Student>>(students, ids, hash_build, hash_lookup, sample);
    };
    const auto avl_sample = [&](int sample) {
        measure_id_index<AVLTree<int, Student>>(students, ids, avl_build, avl_lookup, sample);
    };
    for (int sample = 0; sample < sample_count; ++sample) {
        std::pair<double, Check> indexed;
        std::pair<double, Check> linear;
        if (sample % 2 == 0) {
            hash_sample(sample);
            avl_sample(sample);
            indexed = measure_year_queries(queries, indexed_search);
            linear = measure_year_queries(queries, linear_search);
        } else {
            avl_sample(sample);
            hash_sample(sample);
            linear = measure_year_queries(queries, linear_search);
            indexed = measure_year_queries(queries, indexed_search);
        }
        if (indexed.second != linear.second) {
            throw std::runtime_error("Year benchmark returned different results for the same queries.");
        }
        indexed_years[sample] = indexed.first;
        linear_years[sample] = linear.first;
    }

    const int size = static_cast<int>(students.size());
    const auto record = [&](const char* operation, const char* method, int operations, Times times) {
        results.push_back({operation, method, order, size, operations, sample_count,
                           median_per_operation(times, operations)});
    };
    record(operations[0], id_methods[0], 1, hash_build);
    record(operations[0], id_methods[1], 1, avl_build);
    record(operations[1], id_methods[0], static_cast<int>(ids.size()), hash_lookup);
    record(operations[1], id_methods[1], static_cast<int>(ids.size()), avl_lookup);
    record(operations[2], year_methods[0], static_cast<int>(queries.size()), indexed_years);
    record(operations[2], year_methods[1], static_cast<int>(queries.size()), linear_years);
}

} // namespace

std::vector<Result> run() {
    std::vector<Result> results;
    for (const int size : {1000, 5000, 20000}) {
        std::vector<Student> students;
        students.reserve(size);
        for (int id = 1; id <= size; ++id) {
            students.emplace_back(id, "Name" + std::to_string(id), "Surname", "Group",
                                  first_year + id % year_count, 4.0);
        }

        std::mt19937 random(42);
        std::vector<int> ids(size);
        std::iota(ids.begin(), ids.end(), 1);
        std::shuffle(ids.begin(), ids.end(), random);
        std::vector<Query> queries;
        std::uniform_int_distribution<int> start_year(first_year, first_year + year_count - 3);
        for (int i = 0; i < 20; ++i) {
            const int year = start_year(random);
            queries.push_back({year, year + 2});
        }

        measure_case(results, students, ids, queries, input_orders[0]);
        std::reverse(students.begin(), students.end());
        measure_case(results, students, ids, queries, input_orders[1]);
        std::shuffle(students.begin(), students.end(), random);
        measure_case(results, students, ids, queries, input_orders[2]);
    }
    return results;
}

void write_csv(const std::filesystem::path& path, const std::vector<Result>& results) {
    std::ofstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path);
    file.imbue(std::locale::classic());
    file << "operation,method,input_order,students,operations_per_sample,samples,median_ns_per_operation\n";
    file << std::fixed << std::setprecision(3);
    for (const auto& result : results) {
        file << result.operation << ',' << result.method << ',' << result.input_order << ','
             << result.students << ',' << result.operations_per_sample << ',' << result.samples
             << ',' << result.median_ns_per_operation << '\n';
    }
    file.close();
}

} // namespace student_benchmarks
