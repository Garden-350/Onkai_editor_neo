#include "pch.h"
#include "ChartCamera.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using nlohmann::json;

namespace
{
	//ここに書くものはゲーム側のCameraTrack.hのCameraPresetsと同じ名前と値にしてください！
	struct Preset
	{
		const char* name;	//譜面に書く名前
		const char* label;	//ボタンの名前
		float eye[3];		//カメラの位置
		float target[3];	//見る先
		ImU32 color;		//帯の色
	};
	const Preset kPresets[] =
	{
		{"default", u8"通常時",	   {    0.0f,  630.0f, -880.0f },  {  0.0f, -480.0f, 290.0f }, IM_COL32(170, 170, 185, 255)},	//Stage1が決めるカメラ
		{ "front",   u8"正面",     {    0.0f,  150.0f, -2000.0f }, {   0.0f,  150.0f,   0.0f }, IM_COL32(240, 120, 110, 255) },
		{ "low",     u8"低い",     {    0.0f,  250.0f, -1250.0f }, {   0.0f, -430.0f, 450.0f }, IM_COL32(240, 170,  90, 255) },
		{ "far",     u8"引き",     {    0.0f,  850.0f, -1350.0f }, {   0.0f, -480.0f, 350.0f }, IM_COL32(230, 220, 100, 255) },
		{ "high",    u8"高い",     {    0.0f, 1300.0f,  -800.0f }, {   0.0f, -480.0f, 450.0f }, IM_COL32(140, 220, 120, 255) },
		{ "right",   u8"右",       {  520.0f,  560.0f,  -900.0f }, {  60.0f, -480.0f, 350.0f }, IM_COL32(90, 210, 200, 255) },
		{ "left",    u8"左",       { -520.0f,  560.0f,  -900.0f }, { -60.0f, -480.0f, 350.0f }, IM_COL32(100, 170, 240, 255) },
		{ "rightup", u8"右上",     {  420.0f, 1300.0f,  -900.0f }, {  40.0f, -480.0f, 400.0f }, IM_COL32(150, 140, 240, 255) },
		{ "leftup",  u8"左上",     { -420.0f, 1300.0f,  -900.0f }, { -40.0f, -480.0f, 400.0f }, IM_COL32(200, 130, 240, 255) },
		{ "top",     u8"上",   {    0.0f,  150.0f, -2000.0f }, {   0.0f,  150.0f,   0.0f }, IM_COL32(255, 200, 120, 255) },
		{ "custom",  u8"自由",     {    0.0f,  630.0f,  -880.0f }, {   0.0f, -480.0f, 290.0f }, IM_COL32(240, 140, 200, 255) },	// 位置を数字で決める
	};
	constexpr int kPresetCount = (int)(sizeof(kPresets) / sizeof(kPresets[0]));
	constexpr int kCustomIndex = kPresetCount - 1;	//一番最後がカスタムになる

	//名前->何番目か　知らなかったら0=default
	int PresetIndex(const std::string& name)
	{
		for (int i = 0; i < kPresetCount; i++)
		{
			if (name == kPresets[i].name)
			{
				return i;
			}
		}
		return 0;
	}
	ImU32 WithAlpha(ImU32 c, int a) { return (c & 0x00FFFFFF) | ((ImU32)a << 24); }

	//状態
	std::vector<EditorCameraShot> g_Items;
	int g_Selected = -1;
	int g_PlaceKind = -1;	//置く行先
	std::string g_Message;

	//ドラッグ
	enum class Drag { None, Move, Head, Tail };
	Drag g_Drag = Drag::None;
	int g_DragIndex = -1;
	float g_DragGrab = 0.0f;	//つかんだところと始まりの時刻の差

	//時間
	float BeatSec(const EditorTimeInfo& t) { return (t.bpm > 0.0f) ? 60.0f / t.bpm : 0.5f; }
	float BarSec(const EditorTimeInfo& t) { return BeatSec(t) * (float)std::max(1, t.beatsPerMeasure); }

	//12小節3拍の形にする。一小節目の一拍目=offset
	std::string BarBeat(const EditorTimeInfo& t, float sec)
	{
		int bpb = std::max(1, t.beatsPerMeasure);
		float beats = (sec - t.offset) / BeatSec(t);
		int bar = (int)std::floor(beats / bpb);
		float beatIn = beats - (float)(bar * bpb) + 1.0f;
		char buf[64];
		if (std::fabs(beatIn - std::round(beatIn)) < 0.01f)
			sprintf_s(buf, u8"%d小節 %d拍", bar + 1, (int)std::round(beatIn));
		else
			sprintf_s(buf, u8"%d小節 %.2f拍", bar + 1, beatIn);
		return buf;
	}

	//ほかのカメラと時間が重なるか。カメラは一つしかないから重ならないようにする
	bool Overlaps(float a, float b, int skip)
	{
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			if (i == skip) continue;
			if (a < g_Items[i].end - 0.0001f && b >  g_Items[i].start + 0.00001f) return true;
		}
		return false;
	}

	//時刻の順に並べる
	void SortKeepSelection()
	{
		EditorCameraShot sel;
		bool has = (g_Selected >= 0 && g_Selected < (int)g_Items.size());
		if (has) sel = g_Items[g_Selected];
		std::sort(g_Items.begin(), g_Items.end(), [](const EditorCameraShot& a, const EditorCameraShot& b) { return a.start < b.start; });
		g_Selected = -1;
		if(has)
			for(int i = 0; i < (int)g_Items.size(); i++)
				if (g_Items[i].start == sel.start && g_Items[i].end == sel.end) { g_Selected = i; break; }
	}

	json Vec3Json(const float v[3]) { return json{ { "x", v[0] }, { "y", v[1] }, { "z", v[2] } }; }
	void ReadVec3(const json& j, float v[3])
	{
		if (!j.is_object()) return;
		v[0] = j.value("x", v[0]); v[1] = j.value("y", v[1]); v[2] = j.value("z", v[2]);
	}
}

namespace ChartCamera
{
	std::vector<EditorCameraShot>& Items() { return g_Items; }

	bool SelectedStart(float* outStart)
	{
		if (g_Selected < 0 || g_Selected >= (int)g_Items.size()) return false;
		if (outStart) *outStart = g_Items[g_Selected].start;
		return true;
	}

	//保存・読み込み
	void OnLoad(const json& j, const EditorTimeInfo& t)
	{
		g_Items.clear();
		g_Selected = -1;
		g_Drag = Drag::None;
		g_DragIndex = -1;
		g_Message.clear();
		if (!j.contains("camera") || !j["camera"].is_array()) return;
		for (const auto& c : j["camera"])
		{
			if (!c.is_object()) continue;
			EditorCameraShot s;
			s.preset = c.value("preset", std::string("default"));
			if (c.contains("start") && c.contains("end"))
			{
				s.start = c.value("start", 0.0f);
				s.end = c.value("end", 0.0f);
			}
			else
			{
				int fromMeasure = c.value("fromMeasure", 1);
				float blendBeats = c.value("blendBeats", 2.0f);
				s.end = t.offset + (float)(fromMeasure - 1) * BarSec(t);
				s.start = s.end - blendBeats * BeatSec(t);
			}
			if (c.contains("eye") && c.contains("target"))
			{
				ReadVec3(c["eye"], s.eye);
				ReadVec3(c["target"], s.target);
				s.preset = "custom";
			}
			if (s.end < s.start) std::swap(s.start, s.end);
			g_Items.push_back(s);
		}
		SortKeepSelection();
	}

	void Write(std::ostream& file)
	{
		if (g_Items.empty()) return;
		file << ",\n\"camera\":[\n";
		for (size_t i = 0; i < g_Items.size(); i++)
		{
			const auto& s = g_Items[i];
			json c = { { "preset", s.preset }, { "start", s.start }, { "end", s.end } };
			if (s.preset == "custom")
			{
				c["eye"] = Vec3Json(s.eye);
				c["target"] = Vec3Json(s.target);
			}
			file << c.dump() << (i + 1 < g_Items.size() ? ",\n" : "\n");
		}
		file << "]";
	}

	//カメラ窓
	void DrawPanel(const EditorTimeInfo& t, const std::string& chartName,
		const std::filesystem::path& gameRoot, const std::function<bool()>& saveToGame)
	{
		if (!ImGui::Begin(u8"カメラ###Camera"))
		{
			ImGui::End();
			return;
		}

		// Esc で、置くのをやめる
		if (g_PlaceKind >= 0 && ImGui::IsKeyPressed(ImGuiKey_Escape)) g_PlaceKind = -1;

		//行先ボタン
		ImGui::SeparatorText(u8"置く（行き先を選んで、譜面のレーンをクリック）");
		for (int k = 0; k < kPresetCount; k++)
		{
			if (k > 0 && k % 5 != 0) ImGui::SameLine();	// 5 つで折り返す
			ImVec4 c = ImGui::ColorConvertU32ToFloat4(kPresets[k].color);
			bool active = (g_PlaceKind == k);
			ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(c.x, c.y, c.z, 1.0f) : ImVec4(c.x * 0.45f, c.y * 0.45f, c.z * 0.45f, 0.9f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(c.x * 0.75f, c.y * 0.75f, c.z * 0.75f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(0.05f, 0.05f, 0.08f, 1.0f) : ImVec4(1, 1, 1, 1));
			if (ImGui::Button(kPresets[k].label, ImVec2(64, 0)))
			{
				g_PlaceKind = active ? -1 : k;	// もう一度押すとやめる
				g_Message.clear();
			}
			ImGui::PopStyleColor(3);
			if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kPresets[k].name);
		}
		if (g_PlaceKind >= 0)
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), u8"＞ レーンをクリックすると【%s】へ動くカメラを置きます（Esc・右クリックでやめる）", kPresets[g_PlaceKind].label);
		else
			ImGui::TextDisabled(u8"帯の頭：動き始め　尾の端：着く所　真ん中：丸ごと動かす　右クリック：消す");
		ImGui::TextDisabled(u8"帯は一番左のレーンの左の端に出ます。着いたあとは、次のカメラが動き始めるまでそのまま");
		if (!g_Message.empty())
			ImGui::TextDisabled("%s", g_Message.c_str());

		//一覧
		ImGui::SeparatorText(u8"一覧");
		if (g_Items.empty())
			ImGui::TextDisabled(u8"まだありません");
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			const auto& s = g_Items[i];
			int k = PresetIndex(s.preset);
			char row[160];
			sprintf_s(row, u8"%s  %s 〜 %s###cam%d", kPresets[k].label,
				BarBeat(t, s.start).c_str(), BarBeat(t, s.end).c_str(), i);
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kPresets[k].color));
			if (ImGui::Selectable(row, g_Selected == i)) g_Selected = (g_Selected == i) ? -1 : i;
			ImGui::PopStyleColor();
		}

		//選択中のカメラの設定
		if (g_Selected >= 0 && g_Selected < (int)g_Items.size())
		{
			EditorCameraShot& s = g_Items[g_Selected];
			ImGui::SeparatorText(u8"選んでいるカメラ");
			ImGui::PushItemWidth(150);

			// 行き先：変えられる。custom にした時は、今の行き先の値から始める（そこから少しずつ直せる）
			int idx = PresetIndex(s.preset);
			if (ImGui::BeginCombo(u8"行き先", kPresets[idx].label))
			{
				for (int k = 0; k < kPresetCount; k++)
				{
					if (ImGui::Selectable(kPresets[k].label, k == idx))
					{
						if (k == kCustomIndex && idx != kCustomIndex)
						{
							std::copy(kPresets[idx].eye, kPresets[idx].eye + 3, s.eye);
							std::copy(kPresets[idx].target, kPresets[idx].target + 3, s.target);
						}
						s.preset = kPresets[k].name;
					}
				}
				ImGui::EndCombo();
			}
			if (s.preset == "custom")
			{
				ImGui::DragFloat3(u8"カメラの位置", s.eye, 5.0f, -5000.0f, 5000.0f, "%.0f");
				ImGui::DragFloat3(u8"見る先", s.target, 5.0f, -5000.0f, 5000.0f, "%.0f");
			}

			// 始まり・長さ（拍で動かす。保存は秒）
			const float spb = BeatSec(t);
			float lenBeats = (s.end - s.start) / spb;
			ImGui::Text(u8"動き始め %s　着く %s（%.2f 拍）", BarBeat(t, s.start).c_str(), BarBeat(t, s.end).c_str(), lenBeats);
			float sBeat = (s.start - t.offset) / spb;
			if (ImGui::DragFloat(u8"動き始め（拍）", &sBeat, 0.25f, -16.0f, 100000.0f, "%.2f"))
			{
				float ns = t.offset + sBeat * spb;
				float len = s.end - s.start;
				if (!Overlaps(ns, ns + len, g_Selected)) { s.start = ns; s.end = ns + len; }
			}
			if (ImGui::DragFloat(u8"動く長さ（拍）", &lenBeats, 0.25f, 0.0f, 10000.0f, "%.2f"))
			{
				float ne = s.start + std::max(0.0f, lenBeats) * spb;
				if (!Overlaps(s.start, ne, g_Selected)) s.end = ne;
			}
			ImGui::TextDisabled(u8"長さ 0 にすると、その瞬間にパッと切りかわる");
			ImGui::PopItemWidth();

			if (ImGui::Button(u8"＞ このカメラを確認（F5）"))
			{
				EditorTimeInfo tt = t;
				tt.now = s.start;
				ChartExtras::PlayFromHere(tt, chartName, gameRoot, saveToGame);
			}
			ImGui::SameLine();
			if (ImGui::Button(u8"消す"))
			{
				g_Items.erase(g_Items.begin() + g_Selected);
				g_Selected = -1;
			}
			ImGui::SameLine();
			if (ImGui::Button(u8"選ぶのをやめる")) g_Selected = -1;
		}
		ImGui::End();
	}

	//譜面の上
	bool DrawTimeLine(const TimeLineView& v, const EditorTimeInfo& t)
	{
		if (!v.draw || !v.timeToY || !v.yToTime) return false;
		ImDrawList* draw = v.draw;
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool inLanes = v.hovered && mouse.x >= v.laneX0 && mouse.x < v.laneX1 && mouse.y >= v.yTop && mouse.y <= v.yBottom;
		auto snap = [&](float s) { return v.snap ? v.snap(s) : s; };
		const float spb = BeatSec(t);
		constexpr float kStripW = 10.0f;	//帯の幅 px
		constexpr float kHeadH = 8.0f;		//頭（動き始め）の四角の高さ px
		constexpr float kGrab = 5.0f;		//頭・尾の端をつかめる上下の幅 px
		const float x0 = v.laneX0 + 3.0f;	//帯の左右（一番左のレーンの左の端）
		const float x1 = x0 + kStripW;
		auto rank = [](Drag d) { return d == Drag::Head ? 3 : d == Drag::Tail ? 2 : d == Drag::Move ? 1 : 0; };

		draw->PushClipRect(ImVec2(v.laneX0, v.yTop), ImVec2(v.laneX1, v.yBottom), true);
	
	//カメラの帯
		int hoverIndex = -1;
		Drag hoverPart = Drag::None;
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			const auto& s = g_Items[i];
			float yS = v.timeToY(s.start), yE = v.timeToY(s.end);	// 時間が上へ進むので yE <= yS
			if (yS + kHeadH < v.yTop || yE - kHeadH > v.yBottom) continue;
			const int k = PresetIndex(s.preset);
			const ImU32 c = kPresets[k].color;
			const bool sel = (i == g_Selected);

			//選んでいる時：着く所に、レーンをまたぐうすい線（ここでカメラが着く）
			if (sel) draw->AddLine(ImVec2(v.laneX0, yE), ImVec2(v.laneX1, yE), WithAlpha(c, 110), 1.5f);

			//帯（動いている間）
			draw->AddRectFilled(ImVec2(x0, yE), ImVec2(x1, yS), WithAlpha(c, sel ? 170 : 110));
			//尾の端（着く所）
			draw->AddRectFilled(ImVec2(x0 - 2.0f, yE - 1.5f), ImVec2(x1 + 2.0f, yE + 1.5f), WithAlpha(c, 240));
			//頭（動き始め）
			ImVec2 hA(x0 - 2.0f, yS - kHeadH * 0.5f), hB(x1 + 2.0f, yS + kHeadH * 0.5f);
			draw->AddRectFilled(hA, hB, WithAlpha(c, 255), 2.0f);
			draw->AddRect(hA, hB, sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 26, 200), 2.0f, 0, sel ? 2.0f : 1.0f);
			//着く所の右に、行き先の名前
			{
				const char* label = kPresets[k].label;
				ImVec2 ts = ImGui::CalcTextSize(label);
				ImVec2 p(x1 + 5.0f, yE - ts.y - 1.0f);
				draw->AddRectFilled(ImVec2(p.x - 2.0f, p.y), ImVec2(p.x + ts.x + 2.0f, p.y + ts.y), IM_COL32(15, 15, 20, sel ? 220 : 150), 2.0f);
				draw->AddText(p, WithAlpha(c, sel ? 255 : 200), label);
			}

			//マウス：頭->尾の端->帯の真ん中 の順に優先
			if (inLanes && mouse.x >= x0 - 3.0f && mouse.x <= x1 + 3.0f)
			{
				Drag part = Drag::None;
				if (std::fabs(mouse.y - yS) <= kGrab) part = Drag::Head;
				else if (std::fabs(mouse.y - yE) <= kGrab) part = Drag::Tail;
				else if (mouse.y < yS && mouse.y > yE) part = Drag::Move;
				if (part != Drag::None && rank(part) > rank(hoverPart)) { hoverIndex = i; hoverPart = part; }
			}
		}

		//ドラッグ中
		if (g_DragIndex >= 0)
		{
			if (g_DragIndex < (int)g_Items.size() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				EditorCameraShot& s = g_Items[g_DragIndex];
				float mt = v.yToTime(mouse.y);
				if (g_Drag == Drag::Move)		//真ん中：丸ごと
				{
					float len = s.end - s.start;
					float ns = snap(mt - g_DragGrab);
					if (!Overlaps(ns, ns + len, g_DragIndex)) { s.start = ns; s.end = ns + len; }
					ImGui::SetTooltip(u8"動き始め %s", BarBeat(t, s.start).c_str());
				}
				else if (g_Drag == Drag::Head)	//頭：動き始めだけ（着く所はそのまま。長さ 0 まで縮められる）
				{
					float ns = snap(mt);
					if (ns <= s.end + 0.0001f && !Overlaps(ns, s.end, g_DragIndex)) s.start = std::min(ns, s.end);
					ImGui::SetTooltip(u8"動き始め %s（%.2f 拍）", BarBeat(t, s.start).c_str(), (s.end - s.start) / spb);
				}
				else							//尾の端：着く所だけ
				{
					float ne = snap(mt);
					if (ne >= s.start - 0.0001f && !Overlaps(s.start, ne, g_DragIndex)) s.end = std::max(ne, s.start);
					ImGui::SetTooltip(u8"着く %s（%.2f 拍）", BarBeat(t, s.end).c_str(), (s.end - s.start) / spb);
				}
				ImGui::SetMouseCursor(g_Drag == Drag::Move ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeNS);
			}
			else
			{
				g_DragIndex = -1;
				g_Drag = Drag::None;
				SortKeepSelection();
			}
			draw->PopClipRect();
			return true;
		}

		if (!inLanes) { draw->PopClipRect(); return false; }

		if (hoverIndex < 0 && g_PlaceKind < 0) { draw->PopClipRect(); return false; }

		if (hoverPart == Drag::Move) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		else if (hoverPart == Drag::Head || hoverPart == Drag::Tail) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);

		//置く行先を選んでいるとき：ゴーストを出す
		if (g_PlaceKind >= 0 && hoverIndex < 0)
		{
			float s = snap(v.yToTime(mouse.y));
			float e = s + BarSec(t);
			ImU32 c = kPresets[g_PlaceKind].color;
			float y0 = v.timeToY(s), y1 = v.timeToY(e);
			draw->AddRectFilled(ImVec2(x0, y1), ImVec2(x1, y0), WithAlpha(c, 70));
			draw->AddRectFilled(ImVec2(x0 - 2.0f, y0 - kHeadH * 0.5f), ImVec2(x1 + 2.0f, y0 + kHeadH * 0.5f), WithAlpha(c, 150), 2.0f);
			ImGui::SetTooltip(u8"%s へ：%s から 1 小節かけて動く（あとで帯をドラッグで変えられます）",
				kPresets[g_PlaceKind].label, BarBeat(t, s).c_str());
		}
		else if (hoverIndex >= 0)
		{
			const auto& s = g_Items[hoverIndex];
			ImGui::SetTooltip(u8"カメラ：%s へ\n%s 〜 %s\n頭：動き始め　尾の端：着く所　真ん中：丸ごと動かす\n右クリック：消す",
				kPresets[PresetIndex(s.preset)].label, BarBeat(t, s.start).c_str(), BarBeat(t, s.end).c_str());
		}

		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			if (hoverIndex >= 0)
			{
				g_Selected = hoverIndex;
				g_DragIndex = hoverIndex;
				g_Drag = hoverPart;
				g_DragGrab = v.yToTime(mouse.y) - g_Items[hoverIndex].start;
			}
			else if (g_PlaceKind >= 0)
			{
				//置く：1 小節かけて動く。後ろのカメラとぶつかるなら、その手前まで縮める
				float s = snap(v.yToTime(mouse.y));
				float e = s + BarSec(t);
				for (const auto& o : g_Items)
					if (o.start >= s - 0.0001f && o.start < e) e = o.start;
				if (e <= s + 0.0001f || Overlaps(s, e, -1))
					g_Message = u8"ほかのカメラが動いている所には置けません";
				else
				{
					EditorCameraShot shot;
					shot.preset = kPresets[g_PlaceKind].name;
					shot.start = s;
					shot.end = e;
					std::copy(kPresets[g_PlaceKind].eye, kPresets[g_PlaceKind].eye + 3, shot.eye);
					std::copy(kPresets[g_PlaceKind].target, kPresets[g_PlaceKind].target + 3, shot.target);
					g_Items.push_back(shot);
					g_Selected = (int)g_Items.size() - 1;
					SortKeepSelection();
					g_Message = std::string(kPresets[g_PlaceKind].label) + u8" へ動くカメラを置きました";
				}
			}
		}
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		{
			if (hoverIndex >= 0)
			{
				g_Items.erase(g_Items.begin() + hoverIndex);
				g_Selected = -1;
				g_Message = u8"消しました";
			}
			else if (g_PlaceKind >= 0) g_PlaceKind = -1;	//置いている時の右クリック：置くのをやめる
		}
		draw->PopClipRect();
		return true;	//帯の上と、置いている間は、ノーツの操作をしない
	}
}
