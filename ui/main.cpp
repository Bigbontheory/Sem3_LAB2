#include "database/StudentDatabase.hpp"
#include "Benchmark.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <future>
#include <limits>
#include <map>
#include <string>
#include <string_view>

namespace {
struct Form {
    int id = 1;
    char first[128] = {};
    char last[128] = {};
    char group[128] = {};
    int year = 2026;
    float gpa = 0.0f;
};

bool has_text(const char* value) {
    for (; *value; ++value) {
        if (!std::isspace(static_cast<unsigned char>(*value))) return true;
    }
    return false;
}

enum class View { All, ById, ByYears };

using BenchmarkSeries = std::map<int, std::array<double, 2>>;

void draw_benchmark_plot(const BenchmarkSeries& points, const char* const* methods,
                         const char* unit) {
    constexpr ImU32 colors[]{IM_COL32(97, 190, 255, 255), IM_COL32(255, 179, 105, 255)};
    constexpr int ticks = 4;
    constexpr float height = 220.0f;
    const float width = ImGui::GetContentRegionAvail().x;
    if (points.empty() || width < 220.0f) {
        return;
    }

    double upper_time = 0.001;
    for (const auto& [size, times] : points) {
        upper_time = std::max({upper_time, times[0], times[1]});
    }
    upper_time *= 1.1;
    const int upper_size = points.rbegin()->first;

    ImGui::Text("Median time (%s)", unit);
    for (int method = 0; method < 2; ++method) {
        ImGui::SameLine();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(colors[method]), "%s", methods[method]);
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##benchmark_plot", {width, height});
    const ImVec2 top_left{origin.x + 65, origin.y + 10};
    const ImVec2 bottom_right{origin.x + width - 35, origin.y + height - 23};
    const float plot_width = bottom_right.x - top_left.x;
    const float plot_height = bottom_right.y - top_left.y;
    const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border);
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(top_left, bottom_right, ImGui::GetColorU32(ImGuiCol_FrameBg));

    for (int tick = 0; tick <= ticks; ++tick) {
        const float fraction = static_cast<float>(tick) / ticks;
        const float x = top_left.x + fraction * plot_width;
        const float y = bottom_right.y - fraction * plot_height;
        draw->AddLine({x, top_left.y}, {x, bottom_right.y}, grid);
        draw->AddLine({top_left.x, y}, {bottom_right.x, y}, grid);

        char caption[32];
        std::snprintf(caption, sizeof caption, "%.3g", fraction * upper_time);
        const auto label_size = ImGui::CalcTextSize(caption);
        draw->AddText({top_left.x - label_size.x - 6, y - label_size.y / 2}, text, caption);
        std::snprintf(caption, sizeof caption, "%d", upper_size * tick / ticks);
        draw->AddText({x - ImGui::CalcTextSize(caption).x / 2, bottom_right.y + 4}, text, caption);
    }

    const auto mouse = ImGui::GetIO().MousePos;
    const bool over_plot = ImGui::IsItemHovered() && mouse.y >= top_left.y && mouse.y <= bottom_right.y;
    auto hovered = points.end();
    float nearest = 10.0f;
    ImVec2 previous[2]{};
    for (auto point = points.begin(); point != points.end(); ++point) {
        const float x = top_left.x + static_cast<float>(point->first) / upper_size * plot_width;
        const float distance = std::abs(x - mouse.x);
        if (over_plot && distance < nearest) {
            hovered = point;
            nearest = distance;
        }
        for (int method = 0; method < 2; ++method) {
            const float fraction = static_cast<float>(point->second[method] / upper_time);
            const ImVec2 position{x, bottom_right.y - fraction * plot_height};
            if (point != points.begin()) {
                draw->AddLine(previous[method], position, colors[method], 2.0f);
            }
            draw->AddCircleFilled(position, 4.0f, colors[method]);
            previous[method] = position;
        }
    }
    if (hovered != points.end() && ImGui::BeginTooltip()) {
        ImGui::Text("%d students", hovered->first);
        for (int method = 0; method < 2; ++method) {
            ImGui::Text("%s: %.3f %s", methods[method], hovered->second[method], unit);
        }
        ImGui::EndTooltip();
    }
    ImGui::TextUnformatted("Number of students");
}

struct BenchmarkPanel {
    std::future<std::vector<student_benchmarks::Result>> task;
    std::vector<student_benchmarks::Result> results;
    std::string message;
    bool open = false;
    int comparison = 0;
    int input_order = 0;

    void draw_results() {
        using namespace student_benchmarks;
        ImGui::Combo("Comparison", &comparison, operations, IM_ARRAYSIZE(operations));
        ImGui::Combo("Input order", &input_order, input_orders, IM_ARRAYSIZE(input_orders));

        constexpr const char* complexities[]{
            "Build: hash table O(n) expected, O(n^2) worst case. AVL tree O(n log n).",
            "ID lookup: hash table O(1) expected, O(n) worst case. AVL tree O(log n).",
            "Year range: database index O(y + p) expected. Linear scan O(n)."
        };
        ImGui::TextWrapped("%s", complexities[comparison]);
        if (comparison == 2) {
            ImGui::TextWrapped("y = year nodes visited, p = student IDs copied from those nodes. "
                               "The current iterator starts at the earliest year.");
        }

        const auto* methods = comparison == 2 ? year_methods : id_methods;
        const char* unit = comparison == 0 ? "ms / build" : "us / query";
        const double divisor = comparison == 0 ? 1'000'000.0 : 1'000.0;
        BenchmarkSeries points;
        for (const auto& result : results) {
            if (std::string_view(result.operation) == operations[comparison] &&
                std::string_view(result.input_order) == input_orders[input_order]) {
                const int method = std::string_view(result.method) == methods[0] ? 0 : 1;
                points[result.students][method] = result.median_ns_per_operation / divisor;
            }
        }
        draw_benchmark_plot(points, methods, unit);

        if (ImGui::BeginTable("BenchmarkResults", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            const std::string first_header = std::string(methods[0]) + " (" + unit + ")";
            const std::string second_header = std::string(methods[1]) + " (" + unit + ")";
            ImGui::TableSetupColumn("Students");
            ImGui::TableSetupColumn(first_header.c_str());
            ImGui::TableSetupColumn(second_header.c_str());
            ImGui::TableHeadersRow();
            for (const auto& [size, times] : points) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("%d", size);
                ImGui::TableNextColumn(); ImGui::Text("%.3f", times[0]);
                ImGui::TableNextColumn(); ImGui::Text("%.3f", times[1]);
            }
            ImGui::EndTable();
        }
    }

    void draw() {
        if (task.valid() &&
            task.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                results = task.get();
                message = "Benchmark complete.";
            } catch (const std::exception& error) {
                message = error.what();
            }
        }
        if (!open) {
            return;
        }

        ImGui::SetNextWindowSize(ImVec2(960, 520), ImGuiCond_FirstUseEver);
        const bool visible = ImGui::Begin("Benchmarks", &open);
        if (visible) {
            ImGui::TextUnformatted("Generated students: 1,000 / 5,000 / 20,000");
            ImGui::TextUnformatted("Input order by ID: ascending / descending / shuffled");
            ImGui::TextUnformatted("Median of 5 samples. Search times are per query.");
#ifndef NDEBUG
            ImGui::TextUnformatted("Debug build: use Release for performance comparisons.");
#endif
            ImGui::BeginDisabled(task.valid());
            if (ImGui::Button("Run benchmarks")) {
                try {
                    task = std::async(std::launch::async, student_benchmarks::run);
                    results.clear();
                    message = "Running benchmarks...";
                } catch (const std::exception& error) {
                    message = error.what();
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(results.empty());
            if (ImGui::Button("Export CSV")) {
                try {
                    const auto path = std::filesystem::absolute("student_benchmarks.csv");
                    student_benchmarks::write_csv(path, results);
                    const auto utf8 = path.u8string();
                    message = "Saved: ";
                    message.append(utf8.begin(), utf8.end());
                } catch (const std::exception& error) {
                    message = error.what();
                }
            }
            ImGui::EndDisabled();
            if (!message.empty()) {
                ImGui::TextWrapped("%s", message.c_str());
            }
            if (!results.empty()) {
                draw_results();
            }
        }
        ImGui::End();
    }
};

void draw_ui(StudentDatabase& database, Form& form, int& search_id,
             int& min_year, int& max_year, View& view, std::string& message,
             BenchmarkPanel& benchmarks) {
    ImGui::SetNextWindowSize(ImVec2(1000, 680), ImGuiCond_FirstUseEver);
    ImGui::Begin("Students");
    ImGui::Text("Students: %d", database.size());
    ImGui::SameLine();
    if (ImGui::Button("Benchmarks")) {
        benchmarks.open = true;
    }
    ImGui::Separator();

    ImGui::BeginChild("Controls", ImVec2(300, 0), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted("Add student");
    ImGui::InputInt("ID##add", &form.id);
    ImGui::InputText("First name", form.first, sizeof(form.first));
    ImGui::InputText("Last name", form.last, sizeof(form.last));
    ImGui::InputText("Group", form.group, sizeof(form.group));
    ImGui::InputInt("Admission year", &form.year);
    ImGui::InputFloat("GPA", &form.gpa, 0, 0, "%.2f");
    if (ImGui::Button("Add")) {
        if (!has_text(form.first) || !has_text(form.last) || !has_text(form.group) ||
            form.year < 0 || form.gpa < 0.0f || form.gpa > 5.0f) {
            message = "Enter names, group, nonnegative year and GPA from 0 to 5.";
        } else if (!database.add(Student(form.id, form.first, form.last, form.group,
                                         form.year, form.gpa))) {
            message = "This ID already exists.";
        } else {
            message = "Student added.";
            form = Form{};
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Find or remove by ID");
    ImGui::InputInt("ID##search", &search_id);
    if (ImGui::Button("Find by ID")) {
        view = View::ById;
        message = database.contains(search_id) ? "Student found." : "Student not found.";
    }
    ImGui::SameLine();
    if (ImGui::Button("Remove")) {
        message = database.remove(search_id) ? "Student removed." : "Student not found.";
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Find by admission year");
    ImGui::InputInt("From", &min_year);
    ImGui::InputInt("To", &max_year);
    if (ImGui::Button("Find by years")) {
        if (min_year > max_year) message = "From must not exceed To.";
        else { view = View::ByYears; message.clear(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Show all")) { view = View::All; message.clear(); }
    if (!message.empty()) { ImGui::Separator(); ImGui::TextWrapped("%s", message.c_str()); }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("Results", ImVec2(0, 0), ImGuiChildFlags_Borders);
    const int from = view == View::ByYears ? min_year : std::numeric_limits<int>::min();
    const int to = view == View::ByYears ? max_year : std::numeric_limits<int>::max();
    auto rows = view == View::ById ? DynamicArray<Student>() :
                database.find_by_admission_year_range(from, to);
    if (view == View::ById && database.contains(search_id)) {
        rows.resize(1);
        rows[0] = database.get_by_id(search_id);
    }
    if (view == View::ById) {
        ImGui::Text("ID: %d", search_id);
    } else if (view == View::ByYears) {
        ImGui::Text("Admission years: %d - %d", min_year, max_year);
    } else {
        ImGui::TextUnformatted("All students");
    }
    if (ImGui::BeginTable("StudentsTable", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
        const char* names[] = {"ID", "First name", "Last name", "Group", "Year", "GPA"};
        for (const char* name : names) ImGui::TableSetupColumn(name);
        ImGui::TableHeadersRow();
        for (int i = 0; i < rows.get_size(); ++i) {
            const Student& student = rows[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::Text("%d", student.get_id());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(student.get_first_name().c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(student.get_last_name().c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(student.get_group().c_str());
            ImGui::TableNextColumn(); ImGui::Text("%d", student.get_admission_year());
            ImGui::TableNextColumn(); ImGui::Text("%.2f", student.get_gpa());
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::End();
    benchmarks.draw();
}
} // namespace

int main() {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    GLFWwindow* window = glfwCreateWindow(1200, 750, "Student database", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    StudentDatabase database;
    Form form;
    int search_id = 1, min_year = 2000, max_year = 2030;
    View view = View::All;
    std::string message;
    BenchmarkPanel benchmarks;
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        try { draw_ui(database, form, search_id, min_year, max_year, view, message, benchmarks); }
        catch (const std::exception& error) { message = error.what(); }
        ImGui::Render();
        int width, height;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window);
    }
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}
