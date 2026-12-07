#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <string>
#include <vector>

namespace plugit::editor {

struct LearnLesson {
    int number = 1;
    std::string id;
    std::string track;
    std::string title;
    std::string summary;
    std::string focusNodeTypeId;
    std::string companionNodeTypeId;
    bool isInstrument = true;
    bool usePolyModule = false;
    bool useParallelModule = false;
    std::vector<std::string> steps;
};

class LearnTutorialsCatalog {
public:
    [[nodiscard]] static const std::vector<LearnLesson>& allLessons();
    [[nodiscard]] static std::vector<std::string> trackNames();
    [[nodiscard]] static const LearnLesson* findById(const std::string& id);
    static bool buildLessonPatch(const LearnLesson& lesson,
                                 model::PatchDocument& outDoc,
                                 const nodes::NodeRegistry& registry);
};

} // namespace plugit::editor
