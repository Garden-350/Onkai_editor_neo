#include "pch.h"
#include "ChartLanes.h"
#include "ChartCamera.h"
#include "EditorShell.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <string>

using nlohmann::json;
using DirectX::SimpleMath::Vector2;
using DirectX::SimpleMath::Vector3;
using DirectX::SimpleMath::Vector4;
using DirectX::SimpleMath::Matrix;
using namespace LaneShow;

namespace
{
	//調整用
	const char* kKeyName[6] = { "S", "D", "F", "J", "K", "L" };
	const ImU32 kKeyColor[6] = {
	IM_COL32(255, 110, 150, 255), IM_COL32(255, 170, 80, 255), IM_COL32(245, 225, 90, 255),
	IM_COL32(110, 225, 140, 255), IM_COL32(90, 200, 245, 255), IM_COL32(180, 130, 250, 255) };
	const Vector3 kDefaultEye(0.0f, 630.0f, -880.0f);		//ゲームのカメラ（Stage1Scene の m_FixedEye）
	const Vector3 kDefaultTarget(0.0f, -480.0f, 290.0f);
	constexpr float kFovDeg = 45.0f;						//ゲームの Camera.cpp と同じ
	constexpr float kSheetH = 150.0f;						//下のキーの並びの高さ
	const char* kChannelLabel[ChannelCount] = { u8"ずらし x", u8"ずらし y", u8"傾き", u8"長さ", u8"幅", u8"見える" };

	//データ
	std::vector<Lane> g_Lanes;
	struct TrackSec { int fromMeasure; int dir; };
	std::vector<TrackSec> g_Tracks[6];	//譜面の"tracks"エディターでは読むだけ

	//操作の状態
	enum class Tool { Select, Cut };
	Tool g_Tool = Tool::Select;
	CutMode g_CutMode = CutMode::Short;
	bool g_ShowNotes = true;
	std::vector<int> g_Sel;	//選んでいるレーンのID
	std::vector<Lane> g_Clip;	//コピーしたレーン
	bool g_WantKeys = false;
	bool g_ListFocused = false;	//右のレーンを触っている？
	bool g_ListFocused = false;	//下に出す言葉
	std::string g_Msg;

	enum class Drag { None, Move, Len, Rot, CutLine, SheetKey };
	Drag g_Drag = Drag::None;
	int g_DragLane = -1;
	float g_DragTime = 0.0f;
	Vector3 g_DragHit0;
	float g_Start[ChannelCount] = {};
	ImVec2 g_Mouse0;
	float g_Angle0 = 0.0f;
	bool g_Changed[ChannelCount] = {};
	//ドープシートで選んだキー
	int g_KeyLane = -1, g_KeyCh = -1, g_KeyIdx = -1;
	float g_SheetSpan = 8.0f;	//ドープシートに見せる秒数

	Lane* FindLane(int id)
	{
		for (auto& l : g_Lanes) if (l.id == id) return &l;
		return nullptr;
	}
	bool IsSelected(int id) { return std::find(g_Sel.begin(), g_Sel.end(), id) != g_Sel.end(); }
	void SelectOnly(int id) { g_Sel.clear(); if (id >= 0) g_Sel.push_back(id); }
	int NextId()
	{
		int id = 6;
		for (auto& l : g_Lanes) id = std::max(id, l.id + 1);
		return id;
	}
	void ResetLanes()
	{
		g_Lanes.clear();
		for (int k = 0; k < 6; k++) { Lane l; l.id = k; l.key = k; g_Lanes.push_back(l); }
		g_Sel.clear();
		g_KeyLane = g_KeyCh = g_KeyIdx = -1;
	}

	//キーを打つ
	void SetKey(Lane& l, int ch, float t, float v)
	{
		Curve& c = l.ch[ch];
		Ease e = (ch == Visible) ? Ease::Step : Ease::Smooth;
		if (c.keys.empty())
		{
			float t0 = std::max(0.0f, l.birth);
			if (t > t0 + 0.0005f)c.Set(t0, ChannelDefault(ch), e);
		}
		c.Set(t, v, e);
	}

	float ChannelValue(const State& s, int ch)
	{
		switch (ch)
		{
		case X: return s.x; case Y: return s.y; case Rot: return s.rot;
		case Len: return s.len; case Width: return s.width;
		default: return s.alpha > 0.5f ? 1.0f : 0.0f;
		}
	}

	//長さチャンネルの生の値（切った分はいれない）
	float RawValue(const Lane& l, int ch, float t) { return l.ch[ch].Eval(t, ChannelDefault(ch)); }

	//小節と向き
	float Bar(const EditorTimeInfo& t) { return (t.bpm > 0.0f ? 60.0f / t.bpm : 0.5f) * (float)std::max(1, t.beatsPerMeasure); }
	int MeasureAt(const EditorTimeInfo& t, float sec) { return (int)std::floor((sec - t.offset) / Bar(t)) + 1; }
	int MeasureFrom(const EditorTimeInfo& t, float sec) { return (int)std::ceil((sec - t.offset) / Bar(t) - 0.001f) + 1; }

	//画面の計算
	struct ViewCalc
	{
		Matrix vp;
		Matrix inv;
		Vector3 eye;
		ImVec2 p0, size;
		bool ToScreen(const Vector3& w, ImVec2& out) const
		{
			Vector4 c = Vector4::Transform(Vector4(w.x, w.y, w.z, 1.0f), vp);
			if (c.w <= 1.0f) return false;
			out = ImVec2(p0.x + (c.x / c.w * 0.5f + 0.5f) * size.x, p0.y + (-c.y / c.w * 0.5f + 0.5f) * size.y);
			return true;
		}
		//画面の点からz=planeZの面へのぶつかるところ
		bool PlaneHit(ImVec2 m, float planeZ, Vector3& out) const
		{
			float nx = (m.x - p0.x) / size.x * 2.0f - 1.0f;
			float ny = -((m.y - p0.y) / size.y * 2.0f - 1.0f);
			Vector4 a = Vector4::Transform(Vector4(nx, ny, 0.0f, 1.0f), inv);
			Vector4 b = Vector4::Transform(Vector4(nx, ny, 1.0f, 1.0f), inv);
			Vector3 pa(a.x / a.w, a.y / a.w, a.z / a.w), pb(b.x / b.w, b.y / b.w, b.z / b.w);
			Vector3 d = pb - pa;
			if (std::fabs(d.z) < 1e-5f) return false;
			float k = (planeZ - pa.z) / d.z;
			out = pa + d * k;
			return true;
		}
	};
	ViewCalc MakeView(const ChartLanes::Host& h, float now, ImVec2 p0, ImVec2 size)
	{
		Vector3 eye = kDefaultEye, target = kDefaultTarget;
		if (h.cameraAt)
		{
			Vector3 e, t;
			if (h.cameraAt(now, e, t)) { eye = e; target = t; }
		}
		ViewCalc v;
		Matrix view = DirectX::XMMatrixLookAtLH(eye, target, Vector3::UnitY);
		Matrix proj = DirectX::XMMatrixPerspectiveFovLH(kFovDeg * 0.01745329f, size.x / std::max(1.0f, size.y), 1.0f, 3000.0f);
		v.vp = view * proj;
		v.inv = v.vp.Invert();
		v.eye = eye;
		v.p0 = p0;
		v.size = size;
		return v;
	}
	//レーン一本の今の形
	struct Geo
	{
		Lane* lane = nullptr;
		State st;
		int dir = 0;
		Vector3 judge;	//判定円　ずらし込み
		Vector3 full;	//判定円から一番遠いところ。長さが１の時
		Vector3 side;	//幅の向き
		ImVec2 quad[4];	//画面の四隅
		ImVec2 js, es;	//判定円・先
		bool onScreen = false;
		float depth = 0.0f;
	};
	Geo MakeGeo(Lane& l, const ChartLanes::Host& h, const ViewCalc& v, float now)
	{
		Geo g;
		g.lane = &l;
		g.st = Evaluate(l, now);
		g.dir = ChartLanes::DirAt(l.key, h.time, now);
		Vector3 base = h.judgeAt ? h.judgeAt(l.key, now) : Vector3(-275.0f + 110.0f * l.key, -480.0f, -210.0f);
		g.judge = base + Vector3(g.st.x, g.st.y, 0.0f);
		if (g.st.curtainDone && g.dir == 1) g.st.len = 0.0f;	//幕が開いたあと、奥に変わるまでは出さない
		g.full = RotZ(DirOffset(g.dir), g.st.rot);
		Vector3 axis = g.full; axis.Normalize();
		Vector3 toCam = v.eye - g.judge; toCam.Normalize();
		Vector3 side = axis.Cross(toCam);
		if (side.LengthSquared() < 1e-6f) side = Vector3::UnitX;
		side.Normalize();
		g.side = side * (kBaseWidth * g.st.width * 0.5f);
		Vector3 end = g.judge + g.full * g.st.len;
		bool ok = v.ToScreen(g.judge - g.side, g.quad[0]) && v.ToScreen(g.judge + g.side, g.quad[1])
			&& v.ToScreen(end + g.side, g.quad[2]) && v.ToScreen(end - g.side, g.quad[3])
			&& v.ToScreen(g.judge, g.js) && v.ToScreen(end, g.es);
		g.onScreen = ok;
		g.depth = (g.judge - v.eye).Length();
		return g;
	}

	bool InQuad(const ImVec2 q[4], ImVec2 p)
	{
		auto cross = [](ImVec2 a, ImVec2 b, ImVec2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
		float s0 = cross(q[0], q[1], p), s1 = cross(q[1], q[2], p), s2 = cross(q[2], q[3], p), s3 = cross(q[3], q[0], p);
		return (s0 >= 0 && s1 >= 0 && s2 >= 0 && s3 >= 0) || (s0 <= 0 && s1 <= 0 && s2 <= 0 && s3 <= 0);
	}

	//2本の線分がぶつかるか。ぶつかったら1本目の上の割合
	bool SegHit(ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, float& u)
	{
		float rx = b.x - a.x, ry = b.y - a.y, sx = d.x - c.x, sy = d.y - c.y;
		float den = rx * sy - ry * sx;
		if (std::fabs(den) < 1e-6f) return false;
		float t = ((c.x - a.x) * sy - (c.y - a.y) * sx) / den;
		float w = ((c.x - a.x) * ry - (c.y - a.y) * rx) / den;
		if (t < 0 || t > 1 || w < 0 || w > 1) return false;
		u = t;
		return true;
	}
	ImU32 WithAlpha(ImU32 c, float a)
	{
		int al = (int)std::clamp(a * 255.0f, 0.0f, 255.0f);
		return (c & 0x00FFFFFF) | ((ImU32)al << 24);
	}

	//帯を描く　奥ほど薄い
	void DrawStrip(ImDrawList* dl, const ViewCalc& v, Vector3 a, Vector3 b, Vector3 side, ImU32 col, float alpha)
	{
		const int kSeg = 6;
		for (int i = 0; i < kSeg; i++)
		{
			float t0 = (float)i / kSeg, t1 = (float)(i + 1) / kSeg;
			Vector3 p0 = a + (b - a) * t0, p1 = a + (b - a) * t1;
			ImVec2 q[4];
			if (!(v.ToScreen(p0 - side, q[0]) && v.ToScreen(p0 + side, q[1]) && v.ToScreen(p1 + side, q[2]) && v.ToScreen(p1 - side, q[3]))) continue;
			dl->AddQuadFilled(q[0], q[1], q[2], q[3], WithAlpha(col, alpha * (0.42f - 0.3f * t0)));
		}
	}

	//1レーン分を描く　帯、判定円、切ったところの演出
	void DrawLane(ImDrawList* dl, const ViewCalc& v, Geo& g, bool sel, bool hov, float now)
	{
		Lane& l = *g.lane;
		ImU32 col = kKeyColor[l.key % 6];
		float a = g.st.alpha;
		if (a > 0.01f && g.st.len > 0.001f)
		{
			DrawStrip(dl, v, g.judge, g.judge + g.full * g.st.len, g.side, col, a);
			if (g.onScreen && (sel || hov))
				dl->AddQuad(g.quad[0], g.quad[1], g.quad[2], g.quad[3], sel ? IM_COL32(255, 255, 255, 230) : WithAlpha(col, 0.8f), sel ? 2.5f : 1.2f);
		}
		//判定円
		if (a > 0.01f)
		{
			ImVec2 c, r;
			if (v.ToScreen(g.judge, c) && v.ToScreen(g.judge + g.side * 0.9f, r))
			{
				float rad = std::max(4.0f, std::hypot(r.x - c.x, r.y - c.y));
				dl->AddCircle(c, rad, WithAlpha(col, a), 32, sel ? 3.0f : 2.0f);
				char lab[16];
				if (l.IsCopy()) sprintf_s(lab, "%s'%d", kKeyName[l.key % 6], l.id); else sprintf_s(lab, "%s", kKeyName[l.key % 6]);
				dl->AddText(ImVec2(c.x - 6, c.y + rad + 2), WithAlpha(IM_COL32(255, 255, 255, 255), a), lab);
			}
		}
		//幕が開く途中：残りが左右へ
		if (g.st.curtain >= 0.0f)
		{
			float k = g.st.curtain, e = 1.0f - (1.0f - k) * (1.0f - k);
			Vector3 half = g.side * 0.5f;
			for (int s = -1; s <= 1; s += 2)
			{
				Vector3 off = g.side * ((float)s * (0.5f + 1.6f * e));
				DrawStrip(dl, v, g.judge + off, g.judge + off + g.full * g.st.curtainAt, half, col, (1.0f - k) * a);
			}
		}
		//切れた上の部分が落ちる・切り口の光
		for (const Cut& c : l.cuts)
		{
			Place p = FallingPiece(l, c, now);
			if (!p.active) continue;
			float top = LenBeforeCut(l, c);
			Vector3 pivot = g.judge + g.full * c.at;
			Vector3 tip = g.judge + g.full * std::max(top, c.at);
			auto xf = [&](const Vector3& w) { return pivot + RotZ(w - pivot, p.angle * 57.29578f) + p.move; };
			ImVec2 q[4];
			if (v.ToScreen(xf(pivot - g.side), q[0]) && v.ToScreen(xf(pivot + g.side), q[1])
				&& v.ToScreen(xf(tip + g.side), q[2]) && v.ToScreen(xf(tip - g.side), q[3]))
			{
				dl->AddQuadFilled(q[0], q[1], q[2], q[3], WithAlpha(col, 0.45f * p.alpha));
				dl->AddQuad(q[0], q[1], q[2], q[3], WithAlpha(IM_COL32(255, 255, 255, 255), 0.6f * p.alpha), 1.5f);
			}
			ImVec2 f0, f1;
			if (p.flash > 0.0f && v.ToScreen(pivot - g.side * 1.6f, f0) && v.ToScreen(pivot + g.side * 1.6f, f1))
				dl->AddLine(f0, f1, WithAlpha(IM_COL32(255, 250, 220, 255), p.flash), 2.0f + 6.0f * p.flash);
		}
		//短く切ったあとの切り口（ノーツが出てくる所）
		if (a > 0.01f && g.st.len < RawValue(l, Len, now) - 0.001f && g.st.curtain < 0.0f)
		{
			ImVec2 e0, e1;
			Vector3 e = g.judge + g.full * g.st.len;
			if (v.ToScreen(e - g.side, e0) && v.ToScreen(e + g.side, e1))
				dl->AddLine(e0, e1, WithAlpha(IM_COL32(255, 200, 120, 255), a * (0.6f + 0.4f * std::sin(now * 12.0f))), 3.0f);
		}
	}

	//ドープシート
	void DrawSheet(const ChartLanes::Host& h, float now)
	{
		Lane* l = g_Sel.empty() ? nullptr : FindLane(g_Sel.front());
		ImDrawList* dl = ImGui::GetWindowDrawList();
		ImVec2 p0 = ImGui::GetCursorScreenPos();
		float w = ImGui::GetContentRegionAvail().x;
		const float labelW = 70.0f, rowH = 18.0f;
		const int rows = ChannelCount + 1;
		float h0 = rowH * rows + 18.0f;
		ImGui::InvisibleButton("##sheet", ImVec2(w, h0));
		bool hovered = ImGui::IsItemHovered();
		dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h0), IM_COL32(24, 26, 32, 255));
		if (!l) { dl->AddText(ImVec2(p0.x + 8, p0.y + 6), IM_COL32(160, 160, 170, 255), u8"レーンを選ぶと、キーの並びが出ます"); return; }

		float t0 = now - g_SheetSpan * 0.5f, t1 = now + g_SheetSpan * 0.5f;
		float x0 = p0.x + labelW, x1 = p0.x + w - 6.0f;
		auto tx = [&](float t) { return x0 + (t - t0) / (t1 - t0) * (x1 - x0); };
		auto xt = [&](float x) { return t0 + (x - x0) / (x1 - x0) * (t1 - t0); };
	
		//拍の線
		float beat = h.time.bpm > 0.0f ? 60.0f / h.time.bpm : 0.5f;
		for (float bt = std::floor((t0 - h.time.offset) / beat) * beat + h.time.offset; bt <= t1; bt += beat)
		{
			if (bt < t0) continue;
			int bi = (int)std::lround((bt - h.time.offset) / beat);
			bool bar = (bi % std::max(1, h.time.beatsPerMeasure)) == 0;
			dl->AddLine(ImVec2(tx(bt), p0.y + 16), ImVec2(tx(bt), p0.y + h0), bar ? IM_COL32(90, 95, 110, 255) : IM_COL32(50, 54, 64, 255));
		}
		char buf[128];
		sprintf_s(buf, u8"%s のキー（ホイールで広さ）", l->IsCopy() ? (std::string(kKeyName[l->key]) + "'" + std::to_string(l->id)).c_str() : kKeyName[l->key]);
		dl->AddText(ImVec2(p0.x + 6, p0.y + 1), IM_COL32(200, 200, 210, 255), buf);

		ImVec2 m = ImGui::GetIO().MousePos;
		int hitCh = -1, hitIdx = -1;
		for (int r = 0; r < rows; r++)
		{
			float y = p0.y + 18.0f + r * rowH;
			dl->AddText(ImVec2(p0.x + 6, y + 1), IM_COL32(170, 175, 190, 255), r < ChannelCount ? kChannelLabel[r] : u8"切る");
			dl->AddLine(ImVec2(x0, y + rowH), ImVec2(x1, y + rowH), IM_COL32(40, 43, 52, 255));
			auto diamond = [&](float t, int idx, ImU32 c)
				{
					float x = tx(t);
					if (x < x0 - 6 || x > x1 + 6) return;
					float cy = y + rowH * 0.5f, s = 5.0f;
					bool picked = (g_KeyLane == l->id && g_KeyCh == r && g_KeyIdx == idx);
					dl->AddQuadFilled(ImVec2(x, cy - s), ImVec2(x + s, cy), ImVec2(x, cy + s), ImVec2(x - s, cy), picked ? IM_COL32(255, 255, 255, 255) : c);
					if (hovered && std::fabs(m.x - x) < 6 && std::fabs(m.y - cy) < 7) { hitCh = r; hitIdx = idx; }
				};
			if (r < ChannelCount)
			{
				const Curve& c = l->ch[r];
				for (int i = 0; i < (int)c.keys.size(); i++)
					diamond(c.keys[i].time, i, c.keys[i].ease == Ease::Step ? IM_COL32(240, 140, 90, 255) : c.keys[i].ease == Ease::Linner ? IM_COL32(120, 200, 255, 255) : IM_COL32(250, 210, 90, 255));
			}
			else
			{
				for (int i = 0; i < (int)l->cuts.size(); i++)
					diamond(l->cuts[i].time, i, l->cuts[i].mode == CutMode::Short ? IM_COL32(255, 120, 120, 255) : IM_COL32(220, 120, 255, 255));
			}
		}
		if (l->birth >= 0.0f) dl->AddLine(ImVec2(tx(l->birth), p0.y + 16), ImVec2(tx(l->birth), p0.y + h0), IM_COL32(120, 255, 160, 200), 2.0f);
		dl->AddLine(ImVec2(tx(now), p0.y + 14), ImVec2(tx(now), p0.y + h0), IM_COL32(255, 80, 80, 255), 2.0f);

		//操作
		ImGuiIO& io = ImGui::GetIO();
		if (hovered && io.MouseWheel != 0.0f) g_SheetSpan = std::clamp(g_SheetSpan * (io.MouseWheel > 0 ? 0.8f : 1.25f), 1.0f, 60.0f);
		if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !h.playing)
		{
			if (hitCh >= 0)
			{
				g_KeyLane = l->id; g_KeyCh = hitCh; g_KeyIdx = hitIdx;
				g_Drag = Drag::SheetKey;
				float kt = hitCh < ChannelCount ? l->ch[hitCh].keys[hitIdx].time : l->cuts[hitIdx].time;
				if (h.seek) h.seek(kt);
			}
			else if (m.x >= x0)
			{
				g_KeyLane = g_KeyCh = g_KeyIdx = -1;
				if (h.seek) h.seek(std::max(0.0f, xt(m.x)));
			}
		}
		//キーを横にドラッグして秒を変える
		if (g_Drag == Drag::SheetKey)
		{
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && g_KeyLane == l->id)
			{
				float nt = std::max(0.0f, xt(io.MousePos.x));
				if (g_KeyCh < ChannelCount && g_KeyIdx < (int)l->ch[g_KeyCh].keys.size())
				{
					l->ch[g_KeyCh].keys[g_KeyIdx].time = nt;
				}
				else if (g_KeyCh == ChannelCount && g_KeyIdx < (int)l->cuts.size())
				{
					l->cuts[g_KeyIdx].time = nt;
				}
			}
			else
			{
				//離したら並べ直して、選んだキーを探し直す
				if (g_KeyIdx < 0) {}
				else if (g_KeyCh >= 0 && g_KeyCh < ChannelCount && g_KeyIdx < (int)l->ch[g_KeyCh].keys.size())
				{
					float kt = l->ch[g_KeyCh].keys[g_KeyIdx].time;
					l->ch[g_KeyCh].Sort();
					g_KeyIdx = l->ch[g_KeyCh].Find(kt);
					if (h.seek) h.seek(kt);
				}
				else if (g_KeyCh == ChannelCount && g_KeyIdx < (int)l->cuts.size())
				{
					float kt = l->cuts[g_KeyIdx].time;
					std::sort(l->cuts.begin(), l->cuts.end(), [](const Cut& a, const Cut& b) { return a.time < b.time; });
					for (int i = 0; i < (int)l->cuts.size(); i++) if (l->cuts[i].time == kt) g_KeyIdx = i;
					if (h.seek) h.seek(kt);
				}
				g_Drag = Drag::None;
			}
		}

		//右クリック：繋ぎ方
		if (hovered && hitCh >= 0 && hitCh < ChannelCount && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		{
			g_KeyLane = l->id; g_KeyCh = hitCh; g_KeyIdx = hitIdx;
			ImGui::OpenPopup("##keyEase");
		}
		if (ImGui::BeginPopup("##keyEase"))
		{
			Lane* kl = FindLane(g_KeyLane);
			if (kl && g_KeyCh >= 0 && g_KeyCh < ChannelCount && g_KeyIdx >= 0 && g_KeyIdx < (int)kl->ch[g_KeyCh].keys.size())
			{
				Key& k = kl->ch[g_KeyCh].keys[g_KeyIdx];
				if (ImGui::MenuItem(u8"なめらか", nullptr, k.ease == Ease::Smooth)) k.ease = Ease::Smooth;
				if (ImGui::MenuItem(u8"まっすぐ", nullptr, k.ease == Ease::Linner)) k.ease = Ease::Linner;
				if (ImGui::MenuItem(u8"パッと", nullptr, k.ease == Ease::Step)) k.ease = Ease::Step;
				ImGui::Separator();
				if (ImGui::MenuItem(u8"このキーを消す")) { kl->ch[g_KeyCh].keys.erase(kl->ch[g_KeyCh].keys.begin() + g_KeyIdx); g_KeyIdx = -1; }
			}
			ImGui::EndPopup();
		}
	}

	void DeleteSelectedKey()
	{
		Lane* l = FindLane(g_KeyLane);
		if (!l || g_KeyIdx < 0) return;
		if (g_KeyCh >= 0 && g_KeyCh < ChannelCount && g_KeyIdx < (int)l->ch[g_KeyCh].keys.size())
			l->ch[g_KeyCh].keys.erase(l->ch[g_KeyCh].keys.begin() + g_KeyIdx);
		else if (g_KeyCh == ChannelCount && g_KeyIdx < (int)l->cuts.size())
			l->cuts.erase(l->cuts.begin() + g_KeyIdx);
		g_KeyIdx = -1;
	}

	void CopySelected()
	{
		g_Clip.clear();
		for (int id : g_Sel) if (Lane* l = FindLane(id)) g_Clip.push_back(*l);
		g_Msg = g_Clip.empty() ? u8"コピー：レーンを選んでください" : u8"コピーしました（Ctrl+V で今の時刻に増やす）";
	}

	//今の時刻に増やす：元のレーンの今の様子から始まる、新しいレーン
	void Paste(float now)
	{
		if (g_Clip.empty()) { g_Msg = u8"貼り付け：先に Ctrl+C"; return; }
		g_Sel.clear();
		for (const Lane& src : g_Clip)
		{
			Lane n;
			n.id = NextId();
			n.key = src.key;
			n.parent = src.id;
			n.birth = now;
			State s = Evaluate(src, now);
			const float v[ChannelCount] = { s.x, s.y, s.rot, RawValue(src, Len, now), s.width, 1.0f };
			for (int c = 0; c < ChannelCount; c++) n.ch[c].Set(now, v[c], c == Visible ? Ease::Step : Ease::Smooth);
			g_Lanes.push_back(n);
			g_Sel.push_back(n.id);
		}
		g_Msg = u8"増やしました。ドラッグで分けてください（同じ所に重なっています）";
	}
	void DeleteSelectedLanes()
	{
		int removed = 0;
		for (int id : g_Sel)
		{
			Lane* l = FindLane(id);
			if (!l || !l->IsCopy()) continue;	//元からのレーンは消さない（「見える」を 0 にする）
			g_Lanes.erase(std::remove_if(g_Lanes.begin(), g_Lanes.end(), [id](const Lane& x) { return x.id == id; }), g_Lanes.end());
			removed++;
		}
		g_Sel.clear();
		g_Msg = removed ? u8"増やしたレーンを消しました" : u8"元からのレーンは消せません（「見える」を 0 にしてください）";
	}
}

namespace ChartLanes
{
	std::vector<Lane>& Lanes() { return g_Lanes; }
	bool WantsKeyboard() { return g_WantKeys; }

	int DirAt(int key, const EditorTimeInfo& t, float sec)
	{
		if (key < 0 || key >= 6) return 0;
		std::vector<TrackSec> secs = g_Tracks[key];
		auto add = [&](int measure, int dir)
			{
				for (const auto& s : secs) if (s.fromMeasure == measure) return;	//譜面に書いてある所はそのまま
				secs.push_back({ measure, dir });
			};
		//ゲームの LinkTopCameraToTracks と同じ:「上から」のカメラの間は上から
		std::vector<EditorCameraShot> shots = ChartCamera::Items();
		std::sort(shots.begin(), shots.end(), [](const EditorCameraShot& a, const EditorCameraShot& b) { return a.end < b.end; });
		for (size_t i = 0; i < shots.size(); i++)
		{
			if (shots[i].preset != "top") continue;
			add(std::max(1, MeasureAt(t, shots[i].start)), 1);
			for (size_t j = i + 1; j < shots.size(); j++)
			{
				if (shots[j].preset == "top") continue;
				add(std::max(1, MeasureFrom(t, shots[j].end)), 0);
				break;
			}
		}
		//幕を開けたあとは、次の小節から奥から
		for (const Lane& l : g_Lanes)
		{
			if (l.key != key) continue;
			for (const Cut& c : l.cuts)
				if (c.mode == CutMode::Curtain)
				{
					int m = std::max(1, MeasureFrom(t, c.time + kCurtainOpen));
					secs.erase(std::remove_if(secs.begin(), secs.end(), [m](const TrackSec& s) { return s.fromMeasure == m; }), secs.end());
					secs.push_back({ m, 0 });
				}
		}
		std::sort(secs.begin(), secs.end(), [](const TrackSec& a, const TrackSec& b) { return a.fromMeasure < b.fromMeasure; });
		int measure = MeasureAt(t, sec), dir = 0;
		for (const auto& s : secs) { if (s.fromMeasure <= measure) dir = s.dir; else break; }
		return dir;
	}

	//保存・読み込み
	void OnLoad(const json& j)
	{
		ResetLanes();
		for (auto& t : g_Tracks) t.clear();
		if (j.contains("tracks") && j["tracks"].is_array())
		{
			for (const auto& t : j["tracks"])
			{
				int key = t.value("key", -1);
				if (key < 0 || key >= 6 || !t.contains("sections")) continue;
				for (const auto& s : t["sections"])
				{
					std::string d = s.value("dir", std::string("back"));
					int dir = (d == "top") ? 1 : (d == "right") ? 2 : (d == "left") ? 3 : 0;
					g_Tracks[key].push_back({ s.value("fromMeasure", 1), dir });
				}
			}
		}
		if (!j.contains("lanes") || !j["lanes"].is_array()) return;
		for (const auto& jl : j["lanes"])
		{
			Lane l;
			l.id = jl.value("id", -1);
			l.key = std::clamp(jl.value("key", 0), 0, 5);
			l.parent = jl.value("parent", -1);
			l.birth = jl.value("birth", -1.0f);
			if (l.id < 0) continue;
			for (int c = 0; c < ChannelCount; c++)
			{
				if (!jl.contains(ChannelJson(c))) continue;
				for (const auto& k : jl[ChannelJson(c)])
				{
					std::string e = k.value("ease", std::string("smooth"));
					l.ch[c].keys.push_back({ k.value("t", 0.0f), k.value("v", ChannelDefault(c)),
						e == "step" ? Ease::Step : e == "linear" ? Ease::Linner : Ease::Smooth });
				}
				l.ch[c].Sort();
			}
			if (jl.contains("cuts"))
			{
				for (const auto& k : jl["cuts"])
				{
					Cut cut;
					cut.time = k.value("time", 0.0f);
					cut.at = std::clamp(k.value("at", 0.5f), 0.0f, 1.0f);
					cut.mode = (k.value("mode", std::string("short")) == "curtain") ? CutMode::Curtain : CutMode::Short;
					l.cuts.push_back(cut);
				}
				std::sort(l.cuts.begin(), l.cuts.end(), [](const Cut& a, const Cut& b) { return a.time < b.time; });
			}
			if (Lane* same = FindLane(l.id)) *same = l; else g_Lanes.push_back(l);
		}
	}

	void Write(std::ostream& f)
	{
		bool any = false;
		for (const auto& l : g_Lanes) if (l.HasAnything()) any = true;
		if (!any) return;	//何もしていなければ書かない
		char b[160];
		f << ",\n\"lanes\":[";
		bool firstLane = true;
		for (const auto& l : g_Lanes)
		{
			if (!l.HasAnything()) continue;
			sprintf_s(b, "%s\n {\"id\":%d,\"key\":%d,\"parent\":%d,\"birth\":%.4f", firstLane ? "" : ",", l.id, l.key, l.parent, l.birth);
			f << b;
			firstLane = false;
			for (int c = 0; c < ChannelCount; c++)
			{
				if (l.ch[c].keys.empty()) continue;
				f << ",\"" << ChannelJson(c) << "\":[";
				for (size_t i = 0; i < l.ch[c].keys.size(); i++)
				{
					const Key& k = l.ch[c].keys[i];
					sprintf_s(b, "%s{\"t\":%.4f,\"v\":%.3f,\"ease\":\"%s\"}", i ? "," : "", k.time, k.value,
						k.ease == Ease::Step ? "step" : k.ease == Ease::Linner ? "linear" : "smooth");
					f << b;
				}
				f << "]";
			}
			if (!l.cuts.empty())
			{
				f << ",\"cuts\":[";
				for (size_t i = 0; i < l.cuts.size(); i++)
				{
					sprintf_s(b, "%s{\"time\":%.4f,\"at\":%.3f,\"mode\":\"%s\"}", i ? "," : "", l.cuts[i].time, l.cuts[i].at,
						l.cuts[i].mode == CutMode::Curtain ? "curtain" : "short");
					f << b;
				}
				f << "]";
			}
			f << "}";
		}
		f << "\n]";
	}

	//「レーン」
	void DrawPanel(const Host& h)
	{
		g_WantKeys = false;
		if (g_Lanes.empty()) ResetLanes();
		if (EditorShell::BeginPanel(u8"レーン###LaneShow"))
		{
			const float now = h.time.now;
			g_WantKeys = (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || g_ListFocused) && !ImGui::GetIO().WantTextInput;

			//ツール
			if (ImGui::RadioButton(u8"選ぶ (V)", g_Tool == Tool::Select)) g_Tool = Tool::Select;
			ImGui::SameLine();
			if (ImGui::RadioButton(u8"切る (X)", g_Tool == Tool::Cut)) g_Tool = Tool::Cut;
			ImGui::SameLine();
			ImGui::SetNextItemWidth(90);
			int mode = (int)g_CutMode;
			if (ImGui::Combo(u8"切ったあと", &mode, u8"残す\0幕\0")) g_CutMode = (CutMode)mode;
			ImGui::SameLine();
			ImGui::Checkbox(u8"ノーツを見る", &g_ShowNotes);
			ImGui::SameLine();
			ImGui::TextDisabled("%.3f s%s", now, h.playing ? u8"（再生中は動かせません）" : "");

			//絵
			ImVec2 avail = ImGui::GetContentRegionAvail();
			float viewH = std::max(60.0f, avail.y - kSheetH - 24.0f);
			float viewW = avail.x;
			ImVec2 size(viewW, viewW * 9.0f / 16.0f);
			if (size.y > viewH) size = ImVec2(viewH * 16.0f / 9.0f, viewH);
			ImVec2 cur = ImGui::GetCursorScreenPos();
			ImVec2 p0(cur.x + (avail.x - size.x) * 0.5f, cur.y);
			ImGui::SetCursorScreenPos(p0);
			ImGui::InvisibleButton("##laneView", size, ImGuiButtonFlags_MouseButtonLeft);
			bool viewHovered = ImGui::IsItemHovered();
			ImDrawList* dl = ImGui::GetWindowDrawList();
			dl->PushClipRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), true);
			dl->AddRectFilledMultiColor(p0, ImVec2(p0.x + size.x, p0.y + size.y),
				IM_COL32(18, 16, 40, 255), IM_COL32(18, 16, 40, 255), IM_COL32(8, 8, 16, 255), IM_COL32(8, 8, 16, 255));

			ViewCalc v = MakeView(h, now, p0, size);
			std::vector<Geo> geos;
			for (auto& l : g_Lanes) geos.push_back(MakeGeo(l, h, v, now));

			//マウスの下のレーン（手前のものを優先）
			ImVec2 m = ImGui::GetIO().MousePos;
			int hover = -1;
			float best = 1e9f;
			for (auto& g : geos)
				if (g.onScreen && g.st.alpha > 0.05f && InQuad(g.quad, m) && g.depth < best) { best = g.depth; hover = g.lane->id; }

			//奥のものから描く
			std::vector<Geo*> order;
			for (auto& g : geos) order.push_back(&g);
			std::sort(order.begin(), order.end(), [](Geo* a, Geo* b) { return a->depth > b->depth; });
			for (Geo* g : order) DrawLane(dl, v, *g, IsSelected(g->lane->id), g->lane->id == hover, now);

			//ノーツ（そのキーのレーン全部に流す）
			if (g_ShowNotes && h.notes)
			{
				std::vector<NotePreview> ns;
				h.notes(ns);
				for (const auto& n : ns)
				{
					if (now < n.spawn - 0.01f || now > n.end + 0.05f) continue;
					float span = std::max(0.001f, n.hit - n.spawn);
					for (auto& g : geos)
					{
						if (g.lane->key != n.key || g.st.alpha < 0.05f) continue;
						float head = std::clamp(1.0f - (now - n.spawn) / span, 0.0f, 1.0f);	// 判定円から先へ、どこまでか（1 = 一番遠く）
						float tail = std::clamp(1.0f - (now - n.spawn - (n.end - n.hit)) / span, 0.0f, 1.0f);
						float clip = g.st.noteClip;
						if (head > clip && tail > clip) continue;	//切り口より先にいる間は見せない
						head = std::min(head, clip); tail = std::min(tail, clip);
						ImVec2 a, b;
						if (!v.ToScreen(g.judge + g.full * head, a) || !v.ToScreen(g.judge + g.full * tail, b)) continue;
						ImU32 col = kKeyColor[n.key % 6];
						if (n.end > n.hit + 0.01f) dl->AddLine(a, b, WithAlpha(col, 0.7f * g.st.alpha), 6.0f);
						dl->AddRectFilled(ImVec2(a.x - 9, a.y - 4), ImVec2(a.x + 9, a.y + 4), WithAlpha(IM_COL32(255, 255, 255, 255), g.st.alpha), 3.0f);
						dl->AddRect(ImVec2(a.x - 9, a.y - 4), ImVec2(a.x + 9, a.y + 4), WithAlpha(col, g.st.alpha), 3.0f, 0, 2.0f);
					}
				}
			}

			//選んだレーンの、長さの丸
			Geo* selGeo = nullptr;
			for (auto& g : geos) if (!g_Sel.empty() && g.lane->id == g_Sel.front()) selGeo = &g;
			bool overLenHandle = false;
			if (selGeo && selGeo->onScreen && g_Tool == Tool::Select && !h.playing)
			{
				overLenHandle = std::hypot(m.x - selGeo->es.x, m.y - selGeo->es.y) < 9.0f;
				dl->AddCircleFilled(selGeo->es, 7.0f, overLenHandle ? IM_COL32(255, 255, 255, 255) : IM_COL32(255, 220, 120, 255));
			}

			//操作
			ImGuiIO& io = ImGui::GetIO();
			if (!h.playing && g_Tool == Tool::Select && viewHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				if (overLenHandle && selGeo)
				{
					g_Drag = Drag::Len;
					g_DragLane = selGeo->lane->id;
				}
				else if (hover >= 0)
				{
					if (io.KeyCtrl && !IsSelected(hover)) g_Sel.push_back(hover);
					else if (!IsSelected(hover) || g_Sel.size() > 1) SelectOnly(hover);
					Lane* l = FindLane(hover);
					Geo* g = nullptr;
					for (auto& gg : geos) if (gg.lane->id == hover) g = &gg;
					g_DragLane = hover;
					g_Drag = io.KeyShift ? Drag::Rot : Drag::Move;
					v.PlaneHit(m, g->judge.z, g_DragHit0);
					g_Angle0 = std::atan2(-(m.y - g->js.y), m.x - g->js.x);
					State s = g->st;
					g_Start[X] = s.x; g_Start[Y] = s.y; g_Start[Rot] = s.rot;
					g_Start[Len] = RawValue(*l, Len, now);
				}
				else if (!io.KeyCtrl) SelectOnly(-1);
				g_DragTime = now;
				g_Mouse0 = m;
				for (bool& c : g_Changed) c = false;
			}
			if (!h.playing && g_Tool == Tool::Cut && viewHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
			{
				g_Drag = Drag::CutLine;
				g_Mouse0 = m;
			}

			if (g_Drag == Drag::Move || g_Drag == Drag::Rot || g_Drag == Drag::Len)
			{
				Lane* l = FindLane(g_DragLane);
				Geo* g = nullptr;
				for (auto& gg : geos) if (gg.lane->id == g_DragLane) g = &gg;
				if (!l || !g || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_Drag = Drag::None;
				else if (std::hypot(m.x - g_Mouse0.x, m.y - g_Mouse0.y) > 2.0f)
				{
					float t = g_DragTime;
					if (g_Drag == Drag::Move)
					{
						Vector3 hit;
						if (v.PlaneHit(m, g->judge.z, hit))
						{
							float dx = hit.x - g_DragHit0.x, dy = hit.y - g_DragHit0.y;
							if (io.KeyCtrl) { if (std::fabs(dx) > std::fabs(dy)) dy = 0.0f; else dx = 0.0f; }	// 縦か横だけ
							if (std::fabs(dx) > 0.5f || g_Changed[X]) { SetKey(*l, X, t, g_Start[X] + dx); g_Changed[X] = true; }
							if (std::fabs(dy) > 0.5f || g_Changed[Y]) { SetKey(*l, Y, t, g_Start[Y] + dy); g_Changed[Y] = true; }
						}
					}
					else if (g_Drag == Drag::Rot)
					{
						float ang = std::atan2(-(m.y - g->js.y), m.x - g->js.x);
						float d = (ang - g_Angle0) * 57.29578f;
						if (io.KeyCtrl) d = std::round(d / 15.0f) * 15.0f;	//15度ずつ
						SetKey(*l, Rot, t, g_Start[Rot] + d);
					}
					else
					{
						ImVec2 fs;
						if (v.ToScreen(g->judge + g->full, fs))
						{
							float ax = fs.x - g->js.x, ay = fs.y - g->js.y;
							float len = ((m.x - g->js.x) * ax + (m.y - g->js.y) * ay) / std::max(1.0f, ax * ax + ay * ay);
							SetKey(*l, Len, t, std::clamp(len, 0.0f, 2.0f));
						}
					}
				}
			}
			if (g_Drag == Drag::CutLine)
			{
				dl->AddLine(g_Mouse0, m, IM_COL32(255, 90, 90, 255), 2.0f);
				if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
				{
					int made = 0, notTop = 0;
					for (auto& g : geos)
					{
						if (!g.onScreen || g.st.alpha < 0.05f || g.st.len < 0.01f) continue;
						float u;
						if (!SegHit(g.js, g.es, g_Mouse0, m, u)) continue;
						if (g.dir != 1) { notTop++; continue; }
						Cut c;
						c.time = now;
						c.at = std::clamp(u * g.st.len, 0.02f, 0.98f);
						c.mode = g_CutMode;
						g.lane->cuts.push_back(c);
						std::sort(g.lane->cuts.begin(), g.lane->cuts.end(), [](const Cut& a, const Cut& b) { return a.time < b.time; });
						made++;
					}
					g_Msg = made ? (std::to_string(made) + u8" 本切りました") : notTop ? u8"上から来るレーンだけ切れます" : u8"レーンに線をかけてください";
					g_Drag = Drag::None;
				}
			}
			dl->PopClipRect();

			//キー
			if (g_WantKeys && !h.playing)
			{
				if (ImGui::IsKeyPressed(ImGuiKey_V, false) && !io.KeyCtrl) g_Tool = Tool::Select;
				if (ImGui::IsKeyPressed(ImGuiKey_X, false) && !io.KeyCtrl) g_Tool = Tool::Cut;
				if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C)) CopySelected();
				if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V)) Paste(now);
				if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
				{
					if (g_KeyIdx >= 0) DeleteSelectedKey(); else DeleteSelectedLanes();
				}
				if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { SelectOnly(-1); g_Drag = Drag::None; }
			}

			//キーの並び
			ImGui::SetCursorScreenPos(ImVec2(cur.x, p0.y + size.y + 4.0f));
			DrawSheet(h, now);
			if (!g_Msg.empty()) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.5f, 1.0f), "%s", g_Msg.c_str());
		}
		EditorShell::EndPanel();
	}

	//右：レーン一覧　増やしたりするので追加
	void DrawListPanel(const Host& h)
	{
		if (g_Lanes.empty()) ResetLanes();
		if (EditorShell::BeginPanel(u8"レーン一覧###LaneList"))
		{
			const float now = h.time.now;
			g_ListFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

			//一覧：キーごとに、元のレーンと増やしたレーン
			ImGui::BeginChild("##laneTree", ImVec2(0, 200), true);
			for (int k = 0; k < 6; k++)
			{
				for (auto& l : g_Lanes)
				{
					if (l.key != k) continue;
					State s = Evaluate(l, now);
					char row[160];
					if (l.IsCopy()) sprintf_s(row, u8"    └ %s'%d  （%.2f 秒から）%s###ln%d", kKeyName[k], l.id, l.birth, s.alpha < 0.05f ? u8"  見えない" : "", l.id);
					else sprintf_s(row, u8"%s のレーン%s###ln%d", kKeyName[k], s.alpha < 0.05f ? u8"  見えない" : "", l.id);
					ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kKeyColor[k]));
					if (ImGui::Selectable(row, IsSelected(l.id)))
					{
						if (ImGui::GetIO().KeyCtrl) { if (!IsSelected(l.id)) g_Sel.push_back(l.id); }
						else SelectOnly(l.id);
					}
					ImGui::PopStyleColor();
				}
			}
			ImGui::EndChild();
			if (ImGui::Button(u8"コピー (Ctrl+C)")) CopySelected();
			ImGui::SameLine();
			if (ImGui::Button(u8"今の時刻に増やす (Ctrl+V)") && !h.playing) Paste(now);
			if (ImGui::Button(u8"増やしたレーンを消す (Delete)")) DeleteSelectedLanes();

			//インスペクター：今の時刻の値。変えるとキーが打たれる
			ImGui::Separator();
			Lane* l = g_Sel.empty() ? nullptr : FindLane(g_Sel.front());
			if (!l) { ImGui::TextDisabled(u8"レーンを選ぶと、値が出ます"); EditorShell::EndPanel(); return; }
			ImGui::Text(u8"%s%s  （%.3f 秒）", kKeyName[l->key], l->IsCopy() ? (std::string("'") + std::to_string(l->id)).c_str() : u8" のレーン", now);
			if (l->IsCopy())
			{
				float b = l->birth;
				if (ImGui::DragFloat(u8"生まれる秒", &b, 0.01f, 0.0f, 9999.0f, "%.3f")) l->birth = std::max(0.0f, b);
			}
			ImGui::BeginDisabled(h.playing);
			State s = Evaluate(*l, now);
			const float speed[ChannelCount] = { 1.0f, 1.0f, 0.5f, 0.01f, 0.01f, 1.0f };
			for (int c = 0; c < ChannelCount; c++)
			{
				bool hasKey = l->ch[c].Find(now) >= 0;
				ImGui::PushID(c);
				if (ImGui::SmallButton(hasKey ? u8"◆" : u8"◇"))
				{
					if (hasKey) { auto& ks = l->ch[c].keys; ks.erase(ks.begin() + l->ch[c].Find(now)); }
					else SetKey(*l, c, now, c == Len ? RawValue(*l, Len, now) : ChannelValue(s, c));
				}
				if (ImGui::IsItemHovered()) ImGui::SetTooltip(hasKey ? u8"このキーを消す" : u8"今の値でキーを打つ");
				ImGui::SameLine();
				ImGui::SetNextItemWidth(140);
				if (c == Visible)
				{
					bool vis = s.alpha > 0.5f || (RawValue(*l, Visible, now) > 0.5f);
					if (ImGui::Checkbox(kChannelLabel[c], &vis)) SetKey(*l, c, now, vis ? 1.0f : 0.0f);
				}
				else
				{
					float val = (c == Len) ? RawValue(*l, Len, now) : ChannelValue(s, c);
					if (ImGui::DragFloat(kChannelLabel[c], &val, speed[c], c == Len || c == Width ? 0.0f : -5000.0f, c == Len || c == Width ? 3.0f : 5000.0f, "%.2f"))
						SetKey(*l, c, now, val);
				}
				ImGui::PopID();
			}
			ImGui::EndDisabled();
			ImGui::TextDisabled(u8"◆ = 今の時刻にキーがある");

			//切ったところ
			if (!l->cuts.empty())
			{
				ImGui::Separator();
				ImGui::Text(u8"切る");
				for (int i = 0; i < (int)l->cuts.size(); i++)
				{
					Cut& c = l->cuts[i];
					ImGui::PushID(1000 + i);
					ImGui::SetNextItemWidth(70); ImGui::DragFloat("##t", &c.time, 0.01f, 0.0f, 9999.0f, "%.3f");
					ImGui::SameLine(); ImGui::SetNextItemWidth(60); ImGui::SliderFloat("##at", &c.at, 0.02f, 0.98f, "%.2f");
					ImGui::SameLine(); ImGui::SetNextItemWidth(60);
					int md = (int)c.mode;
					if (ImGui::Combo("##m", &md, u8"残す\0幕\0")) c.mode = (CutMode)md;
					ImGui::SameLine();
					bool del = ImGui::SmallButton(u8"消す");
					ImGui::PopID();
					if (del) { l->cuts.erase(l->cuts.begin() + i); break; }
				}
			}
			//警告
			if (h.notes)
			{
				std::vector<NotePreview> ns;
				h.notes(ns);
				int hidden = 0, curtain = 0;
				for (const auto& n : ns)
				{
					if (n.key != l->key) continue;
					State st = Evaluate(*l, n.hit);
					if (!l->IsCopy() && st.alpha < 0.05f) hidden++;
					if (st.curtain >= 0.0f) curtain++;
				}
				if (hidden) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), u8"見えない間に %d 個のノーツがあります", hidden);
				if (curtain) ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), u8"幕が開いている間に %d 個のノーツがあります", curtain);
			}
		}
		EditorShell::EndPanel();
	}
}