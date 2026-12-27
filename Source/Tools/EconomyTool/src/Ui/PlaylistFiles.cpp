#include <EconomyTool/Ui/PlaylistFiles.h>
#include <EconomyTool/Ui/EconomyFiles.h>
#include <GE/Economy/GeneratorMarshaller.h>
#include <nlohmann/json.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <fstream>
#include <limits>
#include <random>
#include <set>
#include <sstream>
#include <system_error>

namespace {
	using namespace EconomyTool::Ui;
	using json = nlohmann::json;
	namespace fs = std::filesystem;

	size_t Id(const json& value) {
		if(!value.is_number_integer() || value < 1 || value > std::numeric_limits<size_t>::max())
			throw std::invalid_argument("Playlist IDs must be positive integers.");
		return value.get<size_t>();
	}

	bool Matches(const SimulationRun& run, size_t itemId) {
		// Entry IDs were already global across legacy named playlists.
		return run.Human && !run.HillClimb && run.Human->Playlist && run.Human->Playlist->ItemId == itemId;
	}
}

namespace EconomyTool::Ui {
	PlaylistFiles::Document PlaylistFiles::Read() const {
		auto path = m_Root / "playlists.json";
		if(!fs::exists(path)) return {};
		std::ifstream input(path);
		if(!input) throw std::runtime_error("Cannot open playlists.");
		auto value = json::parse(input);
		if(input.bad()) throw std::runtime_error("Cannot read playlists.");
		auto legacy = value.at("version") == 1;
		if(!legacy && value.at("version") != 2)
			throw std::invalid_argument("Unsupported playlists format.");
		Document document{.NextId = Id(value.at("next_id"))};
		std::set<size_t> ids;
		auto append = [&](const json& entries) {
			if(!entries.is_array()) throw std::invalid_argument("Playlist items must be an array.");
			for(auto& entry : entries) {
				auto& variation = entry.at("variation_id");
				if(!entry.at("started").is_boolean()) throw std::invalid_argument("Invalid playlist started flag.");
				PlaylistItem item{Id(entry.at("item_id")),
					{Id(entry.at("economy_id")), variation.is_null() ? std::nullopt : std::optional{Id(variation)}, Id(entry.at("scenario_id"))},
					entry.at("started").get<bool>()};
				if(item.Id >= document.NextId || !ids.insert(item.Id).second)
					throw std::invalid_argument("Invalid playlist item identity or order.");
				document.Items.push_back(item);
			}
		};
		if(legacy) {
			if(!value.at("playlists").is_object()) throw std::invalid_argument("Invalid legacy playlists.");
			for(auto& entries : value.at("playlists")) append(entries);
			std::stable_partition(document.Items.begin(), document.Items.end(), [](auto& item) { return item.Started; });
		} else {
			append(value.at("items"));
			if(!std::is_partitioned(document.Items.begin(), document.Items.end(), [](auto& item) { return item.Started; }))
				throw std::invalid_argument("Started playlist items must precede unstarted items.");
		}
		return document;
	}

	void PlaylistFiles::Write(const Document& document) const {
		json items = json::array();
		for(auto& item : document.Items)
				items.push_back({{"item_id", item.Id}, {"economy_id", item.Target.EconomyId},
					{"variation_id", item.Target.VariationId ? json(*item.Target.VariationId) : json(nullptr)},
					{"scenario_id", item.Target.ScenarioId}, {"started", item.Started}});
		auto text = json{{"version", 2}, {"next_id", document.NextId}, {"items", std::move(items)}}.dump(2) + "\n";
		fs::create_directories(m_Root);
		auto path = m_Root / "playlists.json";
		auto temporary = m_Root / "playlists.json.tmp";
		if(fs::exists(temporary)) throw std::runtime_error("Playlist temporary file already exists.");
		try {
			std::ofstream output(temporary, std::ios::binary);
			if(!output) throw std::runtime_error("Cannot create playlist temporary file.");
			output.write(text.data(), static_cast<std::streamsize>(text.size()));
			output.flush();
			output.close();
			if(!output) throw std::runtime_error("Cannot write playlists.");
			if(!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
				throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot save playlists");
		} catch(...) {
			std::error_code ignored;
			fs::remove(temporary, ignored);
			throw;
		}
	}

	std::vector<PlaylistItem> PlaylistFiles::Load() const { return Read().Items; }

	Scenario PlaylistFiles::Resolve(const PlaylistTarget& target) const {
		if(!target.EconomyId || !target.ScenarioId || target.VariationId == 0)
			throw std::invalid_argument("Playlist IDs must be positive.");
		auto economy = EconomyFiles(m_Root).Load(target.EconomyId, target.VariationId);
		auto scenarios = ScenarioFiles(m_Root, target.VariationId).ListScenarios(target.EconomyId);
		auto found = scenarios.find(target.ScenarioId);
		if(found == scenarios.end() || !found->second.Value)
			throw std::invalid_argument("Playlist scenario is missing or unreadable.");
		auto scenario = *found->second.Value;
		std::ostringstream current, snapshot;
		GE::SerializeGenerators(economy, current);
		GE::SerializeGenerators(scenario.Economy, snapshot);
		if(current.str() != snapshot.str()) throw std::invalid_argument("Playlist scenario no longer matches its economy.");
		if(auto prepared = PrepareSimulation(scenario.Economy, scenario.Inputs); !prepared)
			throw std::invalid_argument("Playlist scenario is not playable: " + prepared.error());
		if(scenario.Economy.Generators.empty() || scenario.Inputs.TimeLimitSeconds <= 0)
			throw std::invalid_argument("Playlist scenario needs generators and a positive time limit.");
		return scenario;
	}

	void PlaylistFiles::Add(const std::vector<PlaylistTarget>& targets) const {
		auto document = Read();
		auto& items = document.Items;
		if(targets.empty()) throw std::invalid_argument("Add at least one playlist item.");
		for(auto& target : targets) {
			Resolve(target);
			if(document.NextId == std::numeric_limits<size_t>::max()) throw std::overflow_error("No playlist item IDs remain.");
			items.push_back({document.NextId++, target});
		}
		Write(document);
	}

	void PlaylistFiles::Remove(size_t itemId) const {
		auto document = Read();
		auto& items = document.Items;
		if(!std::erase_if(items, [&](auto& item) { return item.Id == itemId; })) throw std::invalid_argument("Playlist item not found.");
		Write(document);
	}

	void PlaylistFiles::AddMissing(const std::vector<PlaylistTarget>& targets) const {
		auto queued = Load();
		std::vector<PlaylistTarget> missing;
		for(auto& target : targets) {
			if(std::none_of(queued.begin(), queued.end(), [&](auto& item) { return item.Target == target; })
				&& std::find(missing.begin(), missing.end(), target) == missing.end())
				missing.push_back(target);
		}
		if(!missing.empty()) Add(missing);
	}

	void PlaylistFiles::Shuffle(std::uint64_t seed) const {
		auto document = Read();
		auto& items = document.Items;
		std::mt19937_64 random(seed);
		auto first = std::find_if(items.begin(), items.end(), [](auto& item) { return !item.Started; });
		std::shuffle(first, items.end(), random);
		Write(document);
	}

	PlaylistItem PlaylistFiles::Begin() const {
		auto document = Read();
		auto& items = document.Items;
		if(items.empty()) throw std::invalid_argument("Playlist is empty.");
		Resolve(items.front().Target);
		items.front().Started = true;
		Write(document);
		return items.front();
	}

	PlaylistProgress PlaylistFiles::Progress(const PlaylistItem& item) const {
		ScenarioFiles files(m_Root, item.Target.VariationId);
		PlaylistProgress progress;
		for(auto& [id, entry] : files.ListFeedback(item.Target.EconomyId)) {
			if(entry.Value && entry.Value->ScenarioId == item.Target.ScenarioId && Matches(entry.Value->Run, item.Id))
				return {entry.Value->RunId, id};
		}
		for(auto& [id, entry] : files.ListRuns(item.Target.EconomyId, item.Target.ScenarioId))
			if(entry.Value && Matches(*entry.Value, item.Id)) progress.RunId = id;
		return progress;
	}

	bool PlaylistFiles::Complete(size_t itemId, size_t assessmentId) const {
		auto document = Read();
		auto& items = document.Items;
		auto found = std::find_if(items.begin(), items.end(), [&](auto& item) { return item.Id == itemId; });
		if(found == items.end()) return false;
		if(found != items.begin() || !found->Started) throw std::invalid_argument("Only the current started item can be completed.");
		auto entries = ScenarioFiles(m_Root, found->Target.VariationId).ListFeedback(found->Target.EconomyId);
		auto assessment = entries.find(assessmentId);
		if(assessment == entries.end() || !assessment->second.Value ||
			assessment->second.Value->ScenarioId != found->Target.ScenarioId || !Matches(assessment->second.Value->Run, itemId))
			throw std::invalid_argument("Save feedback for this playlist playthrough before continuing.");
		items.erase(found);
		Write(document);
		return true;
	}
}
