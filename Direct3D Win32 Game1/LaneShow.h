#pragma once

//レーンの見え方を司ってるところ。増やしたり切ったり

#include <vector>
#include <cmath>
#include <algorithm>
#include <SimpleMath.h>
#undef min
#undef max

namespace LaneShow
{
	enum class Ease { Smooth, Linner, Step };	//なめらか、まっすぐ、パッ

	struct Key
	{
		float time = 0.0f;	//時刻
		float value = 0.0f;	//値
		Ease ease = Ease::Smooth;	//補間の仕方
	};

	struct Curve
	{
		std::vector<Key> keys;	//timeの小さい順
		float Eval(float t, float def) const
		{
			if (keys.empty()) return def;
			if (t <= keys.front().time) return keys.front().value;
			if (t >= keys.back().time) return keys.back().value;
			for (size_t i = 0; i + 1 < keys.size(); i++)
			{
				const Key& a = keys[i];
				const Key& b = keys[i + 1];
				if (t > b.time) continue;
				float span = b.time - a.time;
				if (span <= 0.000001f) return b.value;
				float k = (t - a.time) / span;
				if (b.ease == Ease::Step) k = 0.0f;
				else if (b.ease == Ease::Smooth) k = k * k * (3.0f - 2.0f * k);
				return a.value + (b.value - a.value) * k;
			}
			return keys.back().value;
		}
		//+-0.5sにキーがあったら書き換え。なかったら足す
		void Set(float t, float v, Ease e = Ease::Smooth)
		{
			for (auto& k : keys)
				if (std::fabs(k.time - t) < 0.0005f) { k.value = v; return; }
			keys.push_back({ t,v,e });
			std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
		}
		int Find(float t) const
		{
			for(int i = 0; i < (int)keys.size(); i++)
				if (std::fabs(keys[i].time - t) < 0.00005f) return i;
			return -1;
		}
		void Sort()
		{
			std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
		}
	};

	enum Channel { X, Y, Rot, Len, Width, Visible, ChannelCount };
	inline float ChannelDefault(int c) { return (c == Len || c == Width || c == Visible) ? 1.0f : 0.0f; }
	inline const char* ChannelJson(int c)
	{
		static const char* k[] = { "x","y","rot","len","width","visible" };
		return (c >= 0 && c < ChannelCount) ? k[c] : "";
	}

	//切る
	enum class CutMode { Short, Curtain };
	struct Cut
	{
		float time = 0.0f;	//切る秒数
		float at = 0.5f;	//判定円からレーンの長さの何割のところで切るか
		CutMode mode = CutMode::Short;
	};

	struct Lane
	{
		int id = 0;		//id=キー　6からは増やしたレーン
		int key = 0;	//どのキーのノーツが流れるか
		int parent = -1;//どのレーンから増やしたか　元からのレーンは-1
		float birth = -1.0f;	//生まれた秒　-1は最初から
		Curve ch[ChannelCount];
		std::vector<Cut> cuts;	//timeの小さい順

		bool IsCopy() const { return parent >= 0; }
		bool HasAnything() const
		{
			if (IsCopy() || !cuts.empty()) return true;
			for (int c = 0; c < ChannelCount; c++) if (!ch[c].keys.empty()) return true;
			return false;
		}
	};

	//調整用
	constexpr float kFadeSec = 0.25f;	//レーンの出入りのフェード秒
	constexpr float kCutFall = 1.4f;	//切ったレーンが落ちる速さ（秒で1.0m落ちる）
	constexpr float kCurtainOpen = 0.6f;	//カーテンの開く速さ（秒で1.0m開く）
	constexpr float kCutFlash = 0.25f;	//切ったレーンのフラッシュ秒
	constexpr float kBaseWidth = 90.0f;	//レーンの幅の基本値

	//向き　ゲームのLaneDirUtil::SpawnOffsetと同じ値にすること！　0=奥　1=上　2=右　3=下　4=左
	inline DirectX::SimpleMath::Vector3 DirOffset(int dir)
	{
		switch (dir)
		{
		case 1: return DirectX::SimpleMath::Vector3(0.0f, 535.0f, 150.0f);
		case 2: return DirectX::SimpleMath::Vector3(900.0f, 200.0f, 0.0f);
		case 3: return DirectX::SimpleMath::Vector3(-900.0f, 0.0f, 0.0f);
		default: return DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1210.0f);	// 奥：エディターの出現 z=1000、判定 z=-210
		}
	}
	//z軸のまわりに回す（傾き。度）
	inline DirectX::SimpleMath::Vector3 RotZ(const DirectX::SimpleMath::Vector3& v, float deg)
	{
		float r = deg * 0.01745329f, c = std::cos(r), s = std::sin(r);
		return DirectX::SimpleMath::Vector3(v.x * c - v.y * s, v.x * s + v.y * c, v.z);
	}

	//t秒の様子
	struct State
	{
		bool alive = true;	//生きてるか　死んでたら描画しない
		float x = 0, y = 0;	//判定円からのずらし
		float rot = 0;		//傾き
		float len = 1;		//長さ。切った分も
		float width = 1;	//幅
		float alpha = 1;		//透明度
		float noteClip = 1;	//ノーツを見せる長さ
		float curtain = -1;	//幕が開いている途中なら0~1　閉じてるなら-1
		float curtainAt = 0;	//幕が開いている途中の残りの長さ
		bool curtainDone = false;	//幕が開ききったか
	};

	inline State Evaluate(const Lane& l, float t)
	{
		State s;
		s.alive = (l.birth < 0.0f || t >= l.birth);
		s.x = l.ch[X].Eval(t, 0.0f);
		s.y = l.ch[Y].Eval(t, 0.0f);
		s.rot = l.ch[Rot].Eval(t, 0.0f);
		const float lenRaw = std::max(0.0f, l.ch[Len].Eval(t, 1.0f));
		s.len = lenRaw;
		s.width = std::max(0.0f, l.ch[Width].Eval(t, 1.0f));

		//見え方　パッと切り替えてkFadeSecかけてふわっと
		const Curve& vis = l.ch[Visible];
		float a = 1.0f;
		if (!vis.keys.empty())
		{
			float prev = 1.0f, cur = vis.keys.front().value, keyT = -1e9f;
			for (size_t i = 0; i < vis.keys.size(); i++)
			{
				if (vis.keys[i].time > t) break;
				prev = (i == 0) ? 1.0f : vis.keys[i - 1].value;
				cur = vis.keys[i].value;
				keyT = vis.keys[i].time;
			}
			if (t < vis.keys.front().time) cur = prev = vis.keys.front().value;
			float k = std::clamp((t - keyT) / kFadeSec, 0.0f, 1.0f);
			a = (cur > 0.5f ? 1.0f : 0.0f) * k + (prev > 0.5f ? 1.0f : 0.0f) * (1.0f - k);
		}
		if (l.birth >= 0.0f) a *= std::clamp((t - l.birth) / kFadeSec, 0.0f, 1.0f);
		s.alpha = s.alive ? a : 0.0f;

		//切る
		float clip = 1.0f;
		for (const Cut& c : l.cuts)
		{
			if (c.time > t) break;
			if (c.mode == CutMode::Short)
			{
				clip = std::min(clip, c.at);
				s.curtainDone = false;
			}
			else
			{
				float k = (t - c.time) / kCurtainOpen;
				if (k < 1.0f) { s.curtain = k; s.curtainAt = std::min(clip, c.at); clip = 0.0f; s.curtainDone = false; }
				else { clip = 1.0f; s.curtainDone = true; }	//幕が開いた後は普通のレーン
			}
		}
			s.noteClip = (s.curtain >= 0.0f) ? 1.0f : std::min(lenRaw, clip);	//幕の途中はノーツを隠してたらエディターから警告
			s.len = std::min(s.len, clip);
			return s;
		}
		//切った時の長さ　切る直前の見た目の長さ。落ちる部分はat~これ
		inline float LenBeforeCut(const Lane & l, const Cut & c)
		{
			return Evaluate(l, c.time - 0.0001f).len;
		}

		//落ちる部分の動き　時間から計算するのでエディターで巻き戻しても同じ
		struct Place
		{
			bool active = false;
			DirectX::SimpleMath::Vector3 move;	//切った瞬間からどれだけ動いたか（ワールド）
			float angle = 0.0f;	//回転角度
			float alpha = 1.0f;
			float flash = 0.0f;	//切った瞬間のフラッシュ
		};
		inline float Hash01(float a, float b)
		{
			float h = std::sin(a * 12.9898f + b * 78.233f) * 43758.5453f;
			return h - std::floor(h);
		}
		inline Place FallingPiece(const Lane & l, const Cut & c, float t)
		{
			Place p;
			float s = t - c.time;
			if (s < 0.0f || s > kCutFall) return p;
			p.active = true;
			float h1 = Hash01((float)l.id, c.time), h2 = Hash01(c.time, (float)l.id + 3.0f), h3 = Hash01((float)l.id + 7.0f, c.time * 1.7f);
			float side = (h1 < 0.5f) ? -1.0f : 1.0f;
			DirectX::SimpleMath::Vector3 v0(side * (90.0f + 120.0f * h2), 220.0f, -80.0f * h3);	// はじかれる向き
			DirectX::SimpleMath::Vector3 g(0.0f, -2600.0f, 0.0f);								// 重力
			p.move = v0 * s + g * (0.5f * s * s);
			p.angle = side * (1.2f + 1.8f * h3) * s;
			float fadeFrom = kCutFall * 0.6f;
			p.alpha = (s < fadeFrom) ? 1.0f : std::clamp(1.0f - (s - fadeFrom) / (kCutFall - fadeFrom), 0.0f, 1.0f);
			p.flash = std::clamp(1.0f - s / kCutFlash, 0.0f, 1.0f);
			return p;
		}
}