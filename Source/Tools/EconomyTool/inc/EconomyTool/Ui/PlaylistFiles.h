#pragma once

#include <EconomyTool/Ui/ScenarioFiles.h>

namespace EconomyTool::Ui {
	struct PlaylistTarget {
		size_t EconomyId{};
		std::optional<size_t> VariationId;
		size_t ScenarioId{};
		bool operator==(const PlaylistTarget&) const = default;
	};

	struct PlaylistItem {
		size_t Id{};
		PlaylistTarget Target;
		bool Started{};
		bool operator==(const PlaylistItem&) const = default;
	};

	struct PlaylistProgress {
		std::optional<size_t> RunId, AssessmentId;
	};

	class PlaylistFiles {
	public:
		explicit PlaylistFiles(std::filesystem::path root) : m_Root(std::move(root)) {}
		std::vector<PlaylistItem> Load() const;
		void Add(const std::vector<PlaylistTarget>& targets) const;
		void AddMissing(const std::vector<PlaylistTarget>& targets) const;
		void Remove(size_t itemId) const;
		void Shuffle(std::uint64_t seed) const;
		Scenario Resolve(const PlaylistTarget& target) const;
		PlaylistItem Begin() const;
		PlaylistProgress Progress(const PlaylistItem& item) const;
		// Returns false if already removed. Only a saved assessment of this entry can complete it.
		bool Complete(size_t itemId, size_t assessmentId) const;

	private:
		struct Document {
			size_t NextId{1};
			std::vector<PlaylistItem> Items;
		};
		Document Read() const;
		void Write(const Document& document) const;
		std::filesystem::path m_Root;
	};
}
