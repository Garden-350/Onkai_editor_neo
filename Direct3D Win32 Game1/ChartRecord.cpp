#include "pch.h"
#include "ChartRecord.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>

namespace
{
	const ImGuiKey kLaneKeys[6] = { ImGuiKey_S, ImGuiKey_D, ImGuiKey_F, ImGuiKey_J, ImGuiKey_K, ImGuiKey_L };

	struct LaneHold
	{
		bool down = false;
		float startTime = 0.0f;
	};
	LaneHold g_Hold[6];
	bool g_Recording = false;

	struct TakeNote { int lane; float rawStart; float rawEnd; };
	std::vector<TakeNote> g_Take;

	float RawTime(const ChartRecord::Frame& f)
	{
		return std::max(0.0f, f.musicTime - f.latencySec);
	}
	float Median(std::vector<float> v)
	{
		if (v.empty()) return 0.0f;
		std::sort(v.begin(), v.end());
		size_t m = v.size() / 2;
		return (v.size() % 2 == 1) ? v[m] : (v[m - 1] + v[m]) * 0.5f;
	}

	//’@‚¢‚½ŠÔ‚ğƒm[ƒc‚ğ’u‚­ŠÔ‚É’¼‚·
	float ToNoteTime(const ChartRecord::Frame& f)
	{
		float t = f.musicTime - f.latencySec;
		if (f.snap) t = f.snap(t);
		return std::max(0.0f, t);
	}

	//tap or long?
	void Release(int lane, float endTime, const ChartRecord::Frame& f, std::vector<Note>& notes)
	{
		const float startTime = g_Hold[lane].startTime;
		const float hold = endTime - startTime;	//‰Ÿ‚µ‚Ä‚½’·‚³
		const float longSec = ChartRecord::kLong * f.ctx.SecPerBeat();	//ƒƒ“ƒO‚Ì’·‚³

		NoteType type = (hold > longSec) ? LONGNOTE : TAP;
		if (PatternTool::Exists(notes, lane, startTime)) return;	//2‰ñ–Ú—pB2‰ñ–Ú‚É’@‚¢‚½‚Æ‚±‚ë‚É1‰ñ–Ú‚ª‚ ‚Á‚½‚ç’u‚©‚È‚¢

		notes.push_back(PatternTool::MakeNote(
			type, lane, startTime, (type == LONGNOTE) ? hold : 0.0f, -1, f.ctx
		));
	}
}

namespace ChartRecord
{
	void Start()
	{
		g_Recording = true;
		for (auto& h : g_Hold) h = LaneHold();
		g_Take.clear();
	}

	bool IsRecording()
	{
		return g_Recording;
	}

	void Update(const Frame& f)
	{
		if (!g_Recording || !f.playing) return;
		if (ImGui::GetIO().WantTextInput) return;	//•¶š‚ğ‘Å‚Á‚Ä‚¢‚éŠÔ‚Í˜^‚ç‚È‚¢

		for (int lane = 0; lane < 6; lane++)
		{
			bool now = ImGui::IsKeyDown(kLaneKeys[lane]);
			LaneHold& h = g_Hold[lane];

			if (now && !h.down)
			{
				h.down = true;
				h.startTime = RawTime(f);
			}
			else if(!now && h.down)
			{
				h.down = false;
				g_Take.push_back({ lane,h.startTime,RawTime(f) });
			}
		}
	}
	int Stop(const Frame& f, std::vector<Note>& notes)
	{
		if (!g_Recording) return 0;
		g_Recording = false;

		for (int lane = 0; lane < 6; lane++)
		{
			if (!g_Hold[lane].down) continue;
			g_Take.push_back({ lane,g_Hold[lane].startTime,RawTime(f) });
			g_Hold[lane].down = false;
		}
		if (g_Take.empty())return 0;
		std::vector<float> diffs;
		if (f.snap)
			for (const auto& t : g_Take) diffs.push_back(t.rawStart - f.snap(t.rawStart));

		const float bias = Median(diffs);

		//’x‚ê‚ğˆø‚¢‚Ä’u‚­
		const float longSec = kLong * f.ctx.SecPerBeat();
		int placed = 0;
		for (const auto& t : g_Take)
		{
			float start = std::max(0.0f, t.rawStart - bias);
			float end = std::max(start, t.rawEnd - bias);
			if (f.snap)
			{
				start = f.snap(start);
				end = f.snap(end);
			}

			//tap or long?
			bool isLong = (t.rawEnd - t.rawStart) > longSec && end > start;
			NoteType type = isLong ? LONGNOTE : TAP;

			if (PatternTool::Exists(notes, t.lane, start))continue;
			notes.push_back(PatternTool::MakeNote(type, t.lane, start, isLong ? end - start : 0.0f, -1, f.ctx));
			placed++;
		}
		g_Take.clear();
		if (placed > 0) PatternTool::SortNotes(notes);
		return placed;
	}
}
