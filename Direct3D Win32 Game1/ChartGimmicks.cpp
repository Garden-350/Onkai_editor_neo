#include "pch.h"
#include "ChartGimmicks.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using nlohmann::json;

namespace
{
	struct Kind
	{
		const char* label;		// ボタンの名前
		const char* type;		// 譜面に書く type
		float speed;			// 置いた時の速さ（speed の時）
		ImU32 color;			// 演出ノーツの色
	};
	const Kind kKinds[] =
	{
		{ u8"逆走",       "speed", -1.0f, IM_COL32(235, 110, 100, 255) },
		{ u8"低速",       "speed",  0.5f, IM_COL32(240, 190,  90, 255) },
		{ u8"止める",     "speed",  0.0f, IM_COL32(170, 170, 185, 255) },
		{ u8"速くする",   "speed",  2.0f, IM_COL32(110, 200, 240, 255) },
		{ u8"下から戻る", "rise",   1.0f, IM_COL32(200, 130, 240, 255) },	// 始まりの瞬間に判定円の下へ集まって、勢いよく元の位置へ
	};
	constexpr int kKindCount = (int)(sizeof(kKinds) / sizeof(kKinds[0]));

	// 速さの数字から、どの種類に見えるか
	int KindOf(const EditorGimmick& g)
	{
		if (g.type == "rise") return 4;		// 下から戻る
		if (g.speed < -0.001f) return 0;	// 逆走
		if (g.speed < 0.001f) return 2;		// 止める
		if (g.speed < 0.999f) return 1;		// 低速
		return 3;							// 速くする（1 ちょうども、ここ）
	}
	ImU32 WithAlpha(ImU32 c, int a) { return (c & 0x00FFFFFF) | ((ImU32)a << 24); }

	// ---- 状態 ----
	std::vector<EditorGimmick> g_Items;
	int g_Selected = -1;

	int g_PlaceKind = -1;					//置く種類（-1 = 置かない）。ボタンで選ぶ
	std::string g_Message;					//なんかあったら出すメッセージ　重なってるとか

	//演出のドラッグ：帯の真ん中をつかむと丸ごと動く、頭・尾の端をつかむとそこだけ動く（ロングと同じ）
	enum class Drag { None, Move, Head, Tail };	// Move=帯の真ん中で丸ごと Head=頭（始まり） Tail=尾の端（終わり）
	Drag g_Drag = Drag::None;
	int g_DragIndex = -1;
	float g_DragGrab = 0.0f;				//つかんだ所と頭の時刻の差（丸ごと動かす時）


	//時間
	float BeatSec(const EditorTimeInfo& t) { return (t.bpm > 0.0f) ? 60.0f / t.bpm : 0.5f; }

	// 「12 小節 3 拍」の形にする（1 小節目の 1 拍目 = offset）
	std::string BarBeat(const EditorTimeInfo& t, float sec)
	{
		int bpmBar = std::max(1, t.beatsPerMeasure);
		float beats = (sec - t.offset) / BeatSec(t);
		int bar = (int)std::floor(beats / bpmBar);
		float beatIn = beats - (float)(bar * bpmBar) + 1.0f;
		char buf[64];
		if (std::fabs(beatIn - std::round(beatIn)) < 0.01f)
			sprintf_s(buf, u8"%d小節 %d拍", bar + 1, (int)std::round(beatIn));
		else
			sprintf_s(buf, u8"%d小節 %.2f拍", bar + 1, beatIn);
		return buf;
	}

	constexpr int kLaneCount = 6;
	const char* const kLaneNames[kLaneCount] = { "S", "D", "F", "J", "K", "L" };
	constexpr unsigned kAllLanes = (1u << kLaneCount) - 1u;	// 0b111111 = 全レーン

	// "SDF" のような文字にする（全部なら「全レーン」）
	std::string LanesText(unsigned lanes)
	{
		if ((lanes & kAllLanes) == kAllLanes) return u8"全レーン";
		std::string s;
		for (int l = 0; l < kLaneCount; l++)
			if ((lanes >> l) & 1u) s += kLaneNames[l];
		return s;
	}

	// 帯をレーンの中のどこに出すか（種類ごとに横に並べる。速さ=0 一番右、下から戻る=1、増殖=2）
	int TypeSlot(const std::string& type)
	{
		if (type == "speed") return 0;
		if (type == "rise") return 1;
		if (type == "multiply") return 2;
		return 3;
	}

	// 同じ type で、同じレーンにかかる演出と重なるか（skip は自分）。違うレーンなら重ねてよい
	bool Overlaps(float a, float b, int skip, const std::string& type, unsigned lanes)
	{
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			if (i == skip) continue;
			const auto& g = g_Items[i];
			if (g.type != type) continue;
			if ((g.lanes & lanes) == 0u) continue;	// かかるレーンが 1 本もかぶらない
			if (a < g.end - 0.0001f && b > g.start + 0.0001f) return true;
		}
		return false;
	}

	void SortKeepSelection()
	{
		EditorGimmick sel;
		bool has = (g_Selected >= 0 && g_Selected < (int)g_Items.size());
		if (has) sel = g_Items[g_Selected];
		std::sort(g_Items.begin(), g_Items.end(), [](const EditorGimmick& a, const EditorGimmick& b) { return a.start < b.start; });
		g_Selected = -1;
		if (has)
			for (int i = 0; i < (int)g_Items.size(); i++)
				if (g_Items[i].start == sel.start && g_Items[i].end == sel.end && g_Items[i].type == sel.type && g_Items[i].lanes == sel.lanes) { g_Selected = i; break; }
	}

	// 置いた時の長さ（秒）：下から戻る は 1 拍（勢いよく）、ほかは 1 小節
	float DefaultLen(int kind, const EditorTimeInfo& t)
	{
		(void)kind;
		float spb = BeatSec(t);
		return spb * (float)std::max(1, t.beatsPerMeasure);
	}

	// 逆走・止める の中にあるノーツの数
	int NotesInside(const EditorGimmick& g, const std::vector<float>& noteTimes)
	{
		int n = 0;
		for (float t : noteTimes) if (t > g.start + 0.0001f && t < g.end - 0.0001f) n++;
		return n;
	}
}

namespace ChartGimmicks
{
	std::vector<EditorGimmick>& Items() { return g_Items; }
	bool CapturesMouse() { return g_DragIndex >= 0; }

	bool SelectedStart(float* outStart)
	{
		if (g_Selected < 0 || g_Selected >= (int)g_Items.size()) return false;
		if (outStart) *outStart = g_Items[g_Selected].start;
		return true;
	}

	// ============================================================
	// 保存・読み込み
	// ============================================================
	void OnLoad(const json& j)
	{
		g_Items.clear();
		g_Selected = -1;
		g_Drag = Drag::None;
		g_DragIndex = -1;
		g_Message.clear();
		if (!j.contains("gimmicks") || !j["gimmicks"].is_array()) return;
		for (const auto& e : j["gimmicks"])
		{
			if (!e.is_object()) continue;
			EditorGimmick g;
			g.type = e.value("type", std::string("speed"));
			if (g.type != "speed" && g.type != "rise") continue;	// まだ知らない種類
			g.start = e.value("start", 0.0f);
			g.end = e.value("end", 0.0f);
			g.easeIn = e.value("easeIn", 0.5f);
			g.easeOut = e.value("easeOut", 0.5f);
			g.speed = e.value("speed", 1.0f);
			g.height = e.value("hight", 1.0f);
			g.wait = e.value("wait", 0.5f);
			g.from = e.value("from", -0.3f);
			// かかるレーン："lanes":[0,1,2]。書いていなければ全レーン（前の譜面もそのまま読める）
			if (e.contains("lanes") && e["lanes"].is_array())
			{
				g.lanes = 0u;
				for (const auto& l : e["lanes"])
				{
					if (!l.is_number_integer()) continue;
					int lane = l.get<int>();
					if (lane >= 0 && lane < kLaneCount) g.lanes |= 1u << lane;
				}
				if (g.lanes == 0u) continue;	// レーンが 1 本もない演出は読まない
			}
			if (g.end > g.start) g_Items.push_back(g);
		}
		SortKeepSelection();
	}

	void Write(std::ostream& file)
	{
		if (g_Items.empty()) return;
		file << ",\n\"gimmicks\":[\n";
		for (size_t i = 0; i < g_Items.size(); i++)
		{
			const auto& g = g_Items[i];
			json e;
			if (g.type == "rise")
				e = { { "type", g.type }, { "start", g.start }, { "end", g.end }, { "from", g.from } };
			else
				e = { { "type", g.type }, { "start", g.start }, { "end", g.end },
					{ "easeIn", g.easeIn }, { "easeOut", g.easeOut }, { "speed", g.speed } };
			// 全レーンの時は書かない（ゲームは "lanes" が無ければ全レーン）
			if ((g.lanes & kAllLanes) != kAllLanes)
			{
				json lanes = json::array();
				for (int l = 0; l < kLaneCount; l++)
					if ((g.lanes >> l) & 1u) lanes.push_back(l);
				e["lanes"] = lanes;
			}
			file << e.dump() << (i + 1 < g_Items.size() ? ",\n" : "\n");
		}
		file << "]";
	}

	// ============================================================
	// 「演出」の窓
	// ============================================================
	void DrawPanel(const EditorTimeInfo& t, const std::vector<float>& noteTimes,
		const std::string& chartName, const std::filesystem::path& gameRoot, const std::function<bool()>& saveToGame)
	{
		if (!ImGui::Begin(u8"演出###Gimmicks"))
		{
			ImGui::End();
			return;
		}

		// Esc で、置くのをやめる
		if (g_PlaceKind >= 0 && ImGui::IsKeyPressed(ImGuiKey_Escape)) g_PlaceKind = -1;

		// ---- 種類のボタン ----
		ImGui::SeparatorText(u8"置く（種類を選んで、レーンをクリック。Shift＋クリックで全レーン）");
		for (int k = 0; k < kKindCount; k++)
		{
			if (k > 0) ImGui::SameLine();
			ImVec4 c = ImGui::ColorConvertU32ToFloat4(kKinds[k].color);
			bool active = (g_PlaceKind == k);
			ImGui::PushStyleColor(ImGuiCol_Button, active ? ImVec4(c.x, c.y, c.z, 1.0f) : ImVec4(c.x * 0.45f, c.y * 0.45f, c.z * 0.45f, 0.9f));
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(c.x * 0.75f, c.y * 0.75f, c.z * 0.75f, 1.0f));
			ImGui::PushStyleColor(ImGuiCol_Text, active ? ImVec4(0.05f, 0.05f, 0.08f, 1.0f) : ImVec4(1, 1, 1, 1));
			if (ImGui::Button(kKinds[k].label, ImVec2(0, 0)))
			{
				g_PlaceKind = active ? -1 : k;	// もう一度押すとやめる
				g_Message.clear();
			}
			ImGui::PopStyleColor(3);
		}
		if (g_PlaceKind >= 0)
			ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.4f, 1.0f), u8"＞ レーンをクリックすると、そのレーンに【%s】を置きます（Esc・右クリックでやめる）", kKinds[g_PlaceKind].label);
		else
			ImGui::TextDisabled(u8"帯の頭：始まり　尾の端：終わり　真ん中：丸ごと動かす　右クリック：そのレーンから外す");
		ImGui::TextDisabled(u8"帯の頭が判定ラインを通った所で始まり、尾の端で終わります。かかるのは帯があるレーンだけ（本番では見えません）");
		if (!g_Message.empty())
			ImGui::TextDisabled("%s", g_Message.c_str());

		// ---- 一覧 ----
		ImGui::SeparatorText(u8"一覧");
		if (g_Items.empty())
			ImGui::TextDisabled(u8"まだありません");
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			const auto& g = g_Items[i];
			int k = KindOf(g);
			char row[160];
			if (g.type == "rise")
				sprintf_s(row, u8"%s [%s]  %s 〜 %s###gim%d", kKinds[k].label, LanesText(g.lanes).c_str(),
					BarBeat(t, g.start).c_str(), BarBeat(t, g.end).c_str(), i);
			else
				sprintf_s(row, u8"%s [%s]  %s 〜 %s  （×%.2f）###gim%d", kKinds[k].label, LanesText(g.lanes).c_str(),
					BarBeat(t, g.start).c_str(), BarBeat(t, g.end).c_str(), g.speed, i);
			ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kKinds[k].color));
			if (ImGui::Selectable(row, g_Selected == i)) g_Selected = (g_Selected == i) ? -1 : i;
			ImGui::PopStyleColor();
		}

		// ---- 選んでいる演出の設定 ----
		if (g_Selected >= 0 && g_Selected < (int)g_Items.size())
		{
			EditorGimmick& g = g_Items[g_Selected];
			ImGui::SeparatorText(u8"選んでいる演出");
			ImGui::PushItemWidth(150);

			// かかるレーン（チェックで足す・外す。1 本は残す）
			ImGui::TextUnformatted(u8"かかるレーン");
			for (int l = 0; l < kLaneCount; l++)
			{
				ImGui::SameLine();
				bool on = ((g.lanes >> l) & 1u) != 0u;
				ImGui::PushID(l);
				if (ImGui::Checkbox(kLaneNames[l], &on))
				{
					unsigned nl = on ? (g.lanes | (1u << l)) : (g.lanes & ~(1u << l));
					if (nl == 0u) g_Message = u8"レーンは 1 本は残してください";
					else if (Overlaps(g.start, g.end, g_Selected, g.type, nl)) g_Message = u8"そのレーンには同じ種類の演出があります";
					else g.lanes = nl;
				}
				ImGui::PopID();
			}
			ImGui::SameLine();
			if (ImGui::SmallButton(u8"全部"))
			{
				if (Overlaps(g.start, g.end, g_Selected, g.type, kAllLanes)) g_Message = u8"ほかのレーンに同じ種類の演出があります";
				else g.lanes = kAllLanes;
			}

			const bool isRise = (g.type == "rise");
			if (isRise)
			{
				// 範囲の中のタップ 1 つずつに：下からすっと上がる → 待つ → 普通に落ちる（叩く時刻は変わらない）
				ImGui::DragFloat(u8"高さ（秒）", &g.height, 0.01f, 0.1f, 5.0f, "%.2f");
				ImGui::SameLine();
				ImGui::TextDisabled(u8"叩く何秒前の高さまで上がるか（%.2f 拍）", g.height / BeatSec(t));
				ImGui::DragFloat(u8"待つ（秒）", &g.wait, 0.01f, 0.0f, 5.0f, "%.2f");
				ImGui::SameLine();
				ImGui::TextDisabled(u8"上がった所で止まっている時間（%.2f 拍）", g.wait / BeatSec(t));
				g.height = std::clamp(g.height, 0.1f, 5.0f);
				g.wait = std::clamp(g.wait, 0.0f, 5.0f);
				ImGui::TextDisabled(u8"叩く %.2f 秒前に下から上がって、%.2f 秒待って、%.2f 秒かけて落ちてくる",
					g.height + g.wait + 0.15f, g.wait, g.height);
				ImGui::TextDisabled(u8"かかるのは、範囲（帯の頭〜尾の端）の中で叩くタップだけ（ロング・フリックは今まで通り）");
			}
			else
			{
				float speed = g.speed;
				if (ImGui::DragFloat(u8"速さ", &speed, 0.01f, -3.0f, 3.0f, "%.2f"))
					g.speed = std::clamp(speed, -3.0f, 3.0f);
				ImGui::SameLine();
				ImGui::TextDisabled(u8"（1=普通 0=止まる マイナス=逆走）");
			}

			float spb = BeatSec(t);
			float lenBeats = (g.end - g.start) / spb;
			ImGui::Text(u8"始まり %s　長さ %.2f 拍", BarBeat(t, g.start).c_str(), lenBeats);

			float sBeat = (g.start - t.offset) / spb;
			if (ImGui::DragFloat(u8"始まり（拍）", &sBeat, 0.25f, 0.0f, 100000.0f, "%.2f"))
			{
				float ns = t.offset + sBeat * spb;
				float len = g.end - g.start;
				if (!Overlaps(ns, ns + len, g_Selected, g.type, g.lanes) && ns >= 0.0f) { g.start = ns; g.end = ns + len; }
			}
			if (ImGui::DragFloat(u8"長さ（拍）", &lenBeats, 0.25f, 0.25f, 10000.0f, "%.2f"))
			{
				float ne = g.start + std::max(0.25f, lenBeats) * spb;
				if (!Overlaps(g.start, ne, g_Selected, g.type, g.lanes)) g.end = ne;
			}
			if (!isRise)	// 下から戻る は入り・抜けを使わない（長さの間ずっと戻り続ける）
			{
				ImGui::DragFloat(u8"入り（拍）", &g.easeIn, 0.05f, 0.0f, 16.0f, "%.2f");
				ImGui::DragFloat(u8"抜け（拍）", &g.easeOut, 0.05f, 0.0f, 16.0f, "%.2f");
			}
			g.easeIn = std::clamp(g.easeIn, 0.0f, 16.0f);
			g.easeOut = std::clamp(g.easeOut, 0.0f, 16.0f);
			ImGui::PopItemWidth();

			// 逆走：どれくらい先が下から見えるか（入り・抜けの分はざっくり半分にする）
			if (!isRise && g.speed < 0.0f)
			{
				float sec = std::fabs(g.speed) * std::max(0.0f, (g.end - g.start) - 0.5f * (g.easeIn + g.easeOut) * spb);
				ImGui::Text(u8"この先 約 %.1f 拍ぶんの譜面が、判定円の下から上がってくる", sec / spb);
			}
			// 逆走・止める の中のノーツ
			if (!isRise && g.speed <= 0.001f)
			{
				int n = NotesInside(g, noteTimes);
				if (n > 0)
					ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.3f, 1.0f), u8"！ この区間の中にノーツが %d 個あります（読みにくくなります）", n);
			}

			if (ImGui::Button(u8"＞ この演出を確認（F5）"))
			{
				EditorTimeInfo tt = t;
				tt.now = g.start;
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
			ImGui::TextDisabled(u8"選んでいる間の F5 は、この演出の小節から始まります");
		}

		ImGui::End();
	}

	// ============================================================
	// 譜面の上：演出を、かかるレーンの右の端に「細い帯」で描く・置く・選ぶ・動かす
	//   帯の頭（四角）= 始まり、帯の尾の端 = 終わり。ロングノーツと同じ見方
	//   頭をドラッグ：始まりだけ　尾の端をドラッグ：終わりだけ　帯の真ん中をドラッグ：丸ごと
	//   右クリック：そのレーンから外す（最後の 1 本なら演出ごと消す）
	//   種類を選んでいる時：レーンをクリックでそのレーンに置く。Shift＋クリックで全レーン
	// ============================================================
	bool DrawTimeline(const TimelineView& v, const EditorTimeInfo& t)
	{
		if (!v.draw || !v.timeToY || !v.yToTime) return false;
		ImDrawList* draw = v.draw;
		const ImVec2 mouse = ImGui::GetMousePos();
		const bool inLanes = v.hovered && mouse.x >= v.laneX0 && mouse.x < v.laneX1 && mouse.y >= v.yTop && mouse.y <= v.yBottom;
		auto snap = [&](float s) { return v.snap ? v.snap(s) : s; };
		const float spb = BeatSec(t);
		const float minLen = spb * 0.25f;
		const int laneCount = std::clamp(v.laneCount, 1, kLaneCount);
		const float laneW = (v.laneX1 - v.laneX0) / (float)laneCount;
		constexpr float kStripW = 8.0f;		// 帯の幅 px
		constexpr float kStripGap = 3.0f;	// 帯と帯・帯とレーンの端のすき間 px
		constexpr float kHeadH = 8.0f;		// 頭（始まり）の四角の高さ px
		constexpr float kGrab = 5.0f;		// 頭・尾の端をつかめる上下の幅 px

		// レーン lane の、種類の場所 slot の帯の左右の x（レーンの右の端から、種類ごとに左へ並べる）
		auto stripX = [&](int lane, int slot, float& x0, float& x1)
			{
				x1 = v.laneX0 + laneW * (float)(lane + 1) - kStripGap - (kStripW + kStripGap) * (float)slot;
				x0 = x1 - kStripW;
			};
		// つかむ所の強さ：頭 > 尾の端 > 帯の真ん中（重なっていたら強い方）
		auto rank = [](Drag d) { return d == Drag::Head ? 3 : d == Drag::Tail ? 2 : d == Drag::Move ? 1 : 0; };
		const int mouseLane = std::clamp((int)((mouse.x - v.laneX0) / laneW), 0, laneCount - 1);

		draw->PushClipRect(ImVec2(v.laneX0, v.yTop), ImVec2(v.laneX1, v.yBottom), true);

		// ---- 演出 ----
		int hoverIndex = -1;
		int hoverLane = -1;
		Drag hoverPart = Drag::None;
		for (int i = 0; i < (int)g_Items.size(); i++)
		{
			const auto& g = g_Items[i];
			float yS = v.timeToY(g.start), yE = v.timeToY(g.end);	// 時間が上へ進むので yE < yS
			if (yS + kHeadH < v.yTop || yE - kHeadH > v.yBottom) continue;
			const int k = KindOf(g);
			const ImU32 c = kKinds[k].color;
			const bool sel = (i == g_Selected);
			const int slot = TypeSlot(g.type);
			const float yIn = v.timeToY(std::min(g.end, g.start + g.easeIn * spb));		// 入りが終わる所
			const float yOut = v.timeToY(std::max(g.start, g.end - g.easeOut * spb));	// 抜けが始まる所
			bool labelDone = false;

			for (int lane = 0; lane < laneCount; lane++)
			{
				if (!g.HasLane(lane)) continue;
				float x0, x1;
				stripX(lane, slot, x0, x1);

				// 選んでいる時：そのレーンに、始まりと終わりの線をうっすら（どこで始まってどこで終わるか）
				if (sel)
				{
					float lx0 = v.laneX0 + laneW * (float)lane, lx1 = lx0 + laneW;
					draw->AddLine(ImVec2(lx0, yS), ImVec2(lx1, yS), WithAlpha(c, 120), 1.5f);
					draw->AddLine(ImVec2(lx0, yE), ImVec2(lx1, yE), WithAlpha(c, 80), 1.0f);
				}

				// 帯：入り・抜けの所はうすく、効いている所は濃く（下から戻るは入り・抜けを使わない）
				draw->AddRectFilled(ImVec2(x0, yE), ImVec2(x1, yS), WithAlpha(c, sel ? 120 : 80));
				if (g.type != "rise" && yIn > yOut)
					draw->AddRectFilled(ImVec2(x0, yOut), ImVec2(x1, yIn), WithAlpha(c, sel ? 220 : 170));
				// 尾の端（終わり）
				draw->AddRectFilled(ImVec2(x0 - 2.0f, yE - 1.5f), ImVec2(x1 + 2.0f, yE + 1.5f), WithAlpha(c, 240));
				// 頭（始まり）
				ImVec2 hA(x0 - 2.0f, yS - kHeadH * 0.5f), hB(x1 + 2.0f, yS + kHeadH * 0.5f);
				draw->AddRectFilled(hA, hB, WithAlpha(c, 255), 2.0f);
				draw->AddRect(hA, hB, sel ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 26, 200), 2.0f, 0, sel ? 2.0f : 1.0f);

				// 選んでいる時：一番左のレーンの頭の左に、種類の名前
				if (sel && !labelDone)
				{
					const char* label = kKinds[k].label;
					ImVec2 ts = ImGui::CalcTextSize(label);
					ImVec2 p(x0 - ts.x - 8.0f, yS - ts.y * 0.5f);
					draw->AddRectFilled(ImVec2(p.x - 3.0f, p.y - 1.0f), ImVec2(p.x + ts.x + 3.0f, p.y + ts.y + 1.0f), IM_COL32(15, 15, 20, 200), 3.0f);
					draw->AddText(p, WithAlpha(c, 255), label);
					labelDone = true;
				}

				// マウス：この帯のどこにいるか
				if (inLanes && mouse.x >= x0 - 3.0f && mouse.x <= x1 + 3.0f)
				{
					Drag part = Drag::None;
					if (std::fabs(mouse.y - yS) <= kGrab) part = Drag::Head;
					else if (std::fabs(mouse.y - yE) <= kGrab) part = Drag::Tail;
					else if (mouse.y < yS && mouse.y > yE) part = Drag::Move;
					if (part != Drag::None && rank(part) > rank(hoverPart))
					{
						hoverIndex = i;
						hoverLane = lane;
						hoverPart = part;
					}
				}
			}
		}

		// ---- ドラッグ中 ----
		if (g_DragIndex >= 0)
		{
			if (g_DragIndex < (int)g_Items.size() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				EditorGimmick& g = g_Items[g_DragIndex];
				float mt = v.yToTime(mouse.y);
				if (g_Drag == Drag::Move)		// 帯の真ん中：丸ごと
				{
					float len = g.end - g.start;
					float ns = std::max(0.0f, snap(mt - g_DragGrab));
					if (!Overlaps(ns, ns + len, g_DragIndex, g.type, g.lanes)) { g.start = ns; g.end = ns + len; }
					ImGui::SetTooltip(u8"始まり %s", BarBeat(t, g.start).c_str());
				}
				else if (g_Drag == Drag::Head)	// 頭：始まりだけ（終わりはそのまま）
				{
					float ns = std::max(0.0f, snap(mt));
					if (ns < g.end - minLen + 0.0001f && !Overlaps(ns, g.end, g_DragIndex, g.type, g.lanes)) g.start = ns;
					ImGui::SetTooltip(u8"始まり %s（%.2f 拍）", BarBeat(t, g.start).c_str(), (g.end - g.start) / spb);
				}
				else							// 尾の端：終わりだけ
				{
					float ne = snap(mt);
					if (ne > g.start + minLen - 0.0001f && !Overlaps(g.start, ne, g_DragIndex, g.type, g.lanes)) g.end = ne;
					ImGui::SetTooltip(u8"終わり %s（%.2f 拍）", BarBeat(t, g.end).c_str(), (g.end - g.start) / spb);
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

		// 帯の上でもなく、置く種類も選んでいない → いつものノーツの操作
		if (hoverIndex < 0 && g_PlaceKind < 0) { draw->PopClipRect(); return false; }

		if (hoverPart == Drag::Move) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
		else if (hoverPart == Drag::Head || hoverPart == Drag::Tail) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);

		// 置く種類を選んでいる時：置いた時の形をうっすら出す（Shift を押している間は全レーン）
		const unsigned placeLanes = ImGui::GetIO().KeyShift ? kAllLanes : (1u << mouseLane);
		if (g_PlaceKind >= 0 && hoverIndex < 0)
		{
			float s = std::max(0.0f, snap(v.yToTime(mouse.y)));
			float e = s + DefaultLen(g_PlaceKind, t);
			ImU32 c = kKinds[g_PlaceKind].color;
			float y0 = v.timeToY(s), y1 = v.timeToY(e);
			int slot = TypeSlot(kKinds[g_PlaceKind].type);
			for (int lane = 0; lane < laneCount; lane++)
			{
				if (((placeLanes >> lane) & 1u) == 0u) continue;
				float x0, x1;
				stripX(lane, slot, x0, x1);
				draw->AddRectFilled(ImVec2(x0, y1), ImVec2(x1, y0), WithAlpha(c, 70));
				draw->AddRectFilled(ImVec2(x0 - 2.0f, y0 - kHeadH * 0.5f), ImVec2(x1 + 2.0f, y0 + kHeadH * 0.5f), WithAlpha(c, 150), 2.0f);
			}
			ImGui::SetTooltip(u8"%s：%s から %.0f 拍（%s）\nShift＋クリックで全レーン",
				kKinds[g_PlaceKind].label, BarBeat(t, s).c_str(), (e - s) / spb, LanesText(placeLanes).c_str());
		}
		else if (hoverIndex >= 0)
		{
			const auto& g = g_Items[hoverIndex];
			ImGui::SetTooltip(u8"%s（%s）\n%s 〜 %s\n頭：始まり　尾の端：終わり　真ん中：丸ごと動かす\n右クリック：このレーンから外す",
				kKinds[KindOf(g)].label, LanesText(g.lanes).c_str(), BarBeat(t, g.start).c_str(), BarBeat(t, g.end).c_str());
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
				// 置く：決まった長さ（下から戻る は 1 拍、ほかは 1 小節）
				// 後ろに同じ種類・同じレーンの演出があるなら、そこまで縮める
				const std::string type = kKinds[g_PlaceKind].type;
				float s = std::max(0.0f, snap(v.yToTime(mouse.y)));
				float e = s + DefaultLen(g_PlaceKind, t);
				for (const auto& o : g_Items)
					if (o.type == type && (o.lanes & placeLanes) != 0u && o.start >= s - 0.0001f && o.start < e) e = o.start;
				if (e - s < minLen - 0.0001f || Overlaps(s, e, -1, type, placeLanes))
					g_Message = u8"同じレーンに同じ種類の演出があるので置けません";
				else
				{
					EditorGimmick g;
					g.type = type;
					g.start = s;
					g.end = e;
					g.lanes = placeLanes;
					g.speed = kKinds[g_PlaceKind].speed;
					float lenBeats = (e - s) / spb;
					g.easeIn = g.easeOut = std::min(0.5f, lenBeats * 0.25f);	// 短い演出は入り・抜けも短く
					g_Items.push_back(g);
					g_Selected = (int)g_Items.size() - 1;
					SortKeepSelection();
					g_Message = std::string(kKinds[g_PlaceKind].label) + u8" を置きました（" + LanesText(placeLanes) + u8"）";
				}
			}
		}
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		{
			if (hoverIndex >= 0)
			{
				// そのレーンから外す。1 本も残らなければ演出ごと消す
				EditorGimmick& g = g_Items[hoverIndex];
				g.lanes &= ~(1u << hoverLane);
				if (g.lanes == 0u)
				{
					g_Items.erase(g_Items.begin() + hoverIndex);
					g_Selected = -1;
					g_Message = u8"消しました";
				}
				else g_Message = std::string(kLaneNames[hoverLane]) + u8" のレーンから外しました";
			}
			else if (g_PlaceKind >= 0) g_PlaceKind = -1;	// 置いている時の右クリック：置くのをやめる
		}
		draw->PopClipRect();
		return true;	// 帯の上と、置いている間は、ノーツの操作をしない
	}
}
