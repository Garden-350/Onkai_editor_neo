#include "pch.h"
#include "ChartRecord.h"
#include "imgui.h"
#include "EditorShell.h"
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
	bool g_WasPlaying = false;
	bool g_ClickRequested = false;	//ボタンが押されたら変える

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

	int Commit(const ChartRecord::Frame& f, std::vector<Note>& notes)
	{
		// 押したまま止めた分も、ここで離したことにする
		for (int lane = 0; lane < 6; lane++)
		{
			if (!g_Hold[lane].down) continue;
			g_Take.push_back({ lane, g_Hold[lane].startTime, RawTime(f) });
			g_Hold[lane].down = false;
		}
		if (g_Take.empty()) return 0;

		std::vector<float> diffs;
		if (f.snap)
			for (const auto& t : g_Take) diffs.push_back(t.rawStart - f.snap(t.rawStart));

		const float bias = Median(diffs);

		//遅れを引いて置く
		const float longSec = ChartRecord::kLong * f.ctx.SecPerBeat();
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

namespace ChartRecord
{
	void Start()
	{
		g_Recording = true;
		for (auto& h : g_Hold) h = LaneHold();
		g_Take.clear();
		g_ClickRequested = false;
	}

	bool IsRecording()
	{
		return g_Recording;
	}

	// ●（rec.png）／‖（rec_on.png）のボタン。押されたら印を付けるだけ（切りかえは Game::Update が ConsumeClick で受け取って行う）
	//   Stop には Frame（今の時間や MakeNote 用の情報）が要るが、それは Update の中で作っているので、ここでは切りかえない
	bool DrawButton(float size)
	{
		const char* icon = g_Recording ? "rec_on" : "rec";
		const char* tip = g_Recording ? u8"収録をやめる (R)" : u8"収録モード (R)\nスペースで再生しながら S D F J K L で叩くと、ノーツが置かれる";
		// 絵が見つからない時は「REC」という文字のボタンになる。収録モードの間は押されている色にする
		bool clicked = EditorShell::IconButton("RecordButton", icon, "REC", size, g_Recording, tip);
		if (clicked) g_ClickRequested = true;
		return clicked;
	}

	bool ConsumeClick()
	{
		bool c = g_ClickRequested;
		g_ClickRequested = false;
		return c;
	}

	int Update(const Frame& f, std::vector<Note>& notes)
	{
		int placed = 0;
		if (g_Recording)
		{
			if (f.playing && !ImGui::GetIO().WantTextInput)
			{
				for (int lane = 0; lane < 6; lane++)
				{
					bool now = ImGui::IsKeyDown(kLaneKeys[lane]);
					LaneHold& h = g_Hold[lane];

					if (now && !h.down)
					{
						h.down = true;
						h.startTime = RawTime(f);
					}
					else if (!now && h.down)
					{
						h.down = false;
						g_Take.push_back({ lane,h.startTime,RawTime(f) });
					}
				}
			}
		}
		// スペースで止めた（再生 → 止まる に変わった）：叩いた分を置いて、収録モードも終わる（‖ → ● に戻る）
		if (g_Recording && g_WasPlaying && !f.playing)
		{
			placed = Commit(f, notes);
			g_Recording = false;
		}
		g_WasPlaying = f.playing;
		return placed;
	}
	int Stop(const Frame& f, std::vector<Note>& notes)
	{
		if (!g_Recording) return 0;
		int n = Commit(f, notes);
		g_Recording = false;
		return n;
	}
}
