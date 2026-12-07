#pragma once
#include <string>
#include <vector>

namespace plugit::nodes {

struct DatitShowcaseProgram {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    std::string source;
};

// Returns all 20 commercial-grade Datit v2 reference showcase programs (Roadmap 5.59 - 5.68 + Pro Bank 3).
[[nodiscard]] const std::vector<DatitShowcaseProgram>& allDatitV2ShowcasePrograms();

namespace detail {
void appendDatitShowcaseProgramsPart1(std::vector<DatitShowcaseProgram>& out);
void appendDatitShowcaseProgramsPart2(std::vector<DatitShowcaseProgram>& out);
void appendDatitShowcaseProgramsPart3(std::vector<DatitShowcaseProgram>& out);
} // namespace detail

} // namespace plugit::nodes
