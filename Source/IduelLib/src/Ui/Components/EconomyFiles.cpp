#include "Iduel/Ui/Components/EconomyFiles.h"

#include "GE/Economy/GeneratorMarshaller.h"
#include "DesignPatterns/ServiceLocator.h"
#include "Platform/Platform.h"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
namespace {
    using namespace GE;

    std::vector<size_t> FindSavedEconomies(fs::path dir) {
        using namespace std::string_view_literals;

        fs::create_directories(dir);
        std::vector<size_t> result;

        for (const auto& entry : fs::directory_iterator(dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".txt") {
                auto name = entry.path().stem().string();
                if (!name.starts_with("economy_")) continue;
                auto id = Constexpr::TryFromString<size_t>(name.substr("economy_"sv.size()));
                if (id.has_value()) result.push_back(id.value());
            }
        }

        return result;
    }

    void WriteSavedEconomy(const Economy& file, size_t econIndex, fs::path dir) {
        auto path = dir / ("economy_" + std::to_string(econIndex) + ".txt");
        auto stream = std::ofstream(path);
        if (!stream) throw std::runtime_error("Failed to open file for writing: " + path.string());
        SerializeGenerators(file, stream);
        stream.close();

        if (!stream) throw std::runtime_error("Failed to write to file: " + path.string());
    }

	void DeleteSavedEconomy(size_t econIndex, fs::path dir) {
		auto path = dir / ("economy_" + std::to_string(econIndex) + ".txt");
		if (!fs::remove(path)) {
			throw std::runtime_error("Failed to delete economy file: " + path.string());
		}
	}

    Economy ReadSavedEconomy(size_t econIndex, fs::path dir) {
        auto path = dir / ("economy_" + std::to_string(econIndex) + ".txt");
        auto file = std::ifstream(path);

        if (file.is_open()) {
            return DeserializeGenerators(file);
        }

        throw std::runtime_error("Failed to open economy file: " + path.string());
    }
}

namespace Iduel::IduelUi::Components {
    using namespace GE;

    EconomyFiles::EconomyFiles() {
		auto& platform = ServiceLocator::Get().GetRequired<Platform>();
        m_EconPath = platform.GetRootPath() / "economies";
        fs::create_directories(m_EconPath);
    }

	bool EconomyFiles::RenderControls(const char* label, Economy& economy, bool readOnly) {
        ImGui::PushID(label);
        bool changed = false;

        try {
            if (m_RefreshEconomies) {
                auto ids = FindSavedEconomies(m_EconPath);
                m_SavedEconomies.clear();
                for (auto id : ids) {
                    m_SavedEconomies[id] = "Unreadable economy";
                    try {
                        m_SavedEconomies[id] = ReadSavedEconomy(id, m_EconPath).Name;
                    }
                    catch (const std::exception& err) {
                        m_Error = err.what();
                    }
                }
                m_RefreshEconomies = false;
            }

            if(!readOnly) {
                std::array<char, 128> name{};
                economy.Name.copy(name.data(), name.size() - 1);
                if (ImGui::InputText("Economy name", name.data(), name.size())) {
                    economy.Name = name.data();
                }

                if (ImGui::Button("New")) {
					economy = Economy{.Name = "Untitled"};
					m_CurrentEconomyId.reset();
                    //GenPlots.clear();
                    m_Error.reset();
                    changed = true;
                }
                ImGui::SameLine();

                if (ImGui::Button("Save")) {
                    //file.Generators.reserve(GenPlots.size());
                    //for (const auto& plot : GenPlots) {
                    //    file.Generators.push_back(plot.Gen);
                    //}

                    auto nextId = m_SavedEconomies.empty() ? size_t{ 1 } : m_SavedEconomies.rbegin()->first + 1;
                    auto id = m_CurrentEconomyId.value_or(nextId);
                    WriteSavedEconomy(economy, id, m_EconPath);

                    m_CurrentEconomyId = id;
                    m_SavedEconomies[id] = economy.Name;
                    m_Error.reset();
                }
            }

            std::optional<size_t> deletedId;

            for (const auto& [id, name] : m_SavedEconomies) {
                auto key = std::to_string(id);
                ImGui::PushID(key.c_str());
                auto load = ImGui::Button(name.empty() ? "(Unnamed)" : name.c_str());
                if(!readOnly) {
                    ImGui::SameLine();
				    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.6, 0.1, 0.1, 1.0 });
                    auto deleteMe = ImGui::Button("Delete");
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                    if (deleteMe) {
                        DeleteSavedEconomy(id, m_EconPath);
                        deletedId = id;
                        m_CurrentEconomyId.reset();
                        m_Error.reset();
                    }
                }

                if (load) {
                    economy = ReadSavedEconomy(id, m_EconPath);
					m_CurrentEconomyId = id;
                    m_Error.reset();
                    changed = true;
                }
            }
            if(deletedId.has_value()) {
				m_SavedEconomies.erase(deletedId.value());
			}
        }
        catch (const std::exception& err) {
            m_Error = err.what();
            m_RefreshEconomies = false;
        }

        if (m_Error.has_value()) {
            ImGui::TextWrapped("%s", m_Error->c_str());
        }

        ImGui::PopID();
        return changed;
	}
}