#pragma once
#include <filesystem>
#include <functional>
#include <ostream>
#include <string>
#include <vector>
#include "json.hpp"
#include "ChartExtras.h"	// EditorTimeInfo

struct ImDrawList;

struct EditorGimmick
{
	unsigned lanes = 0x3Fu;	// かかるレーン（ビット）：1 番目のビット=S, 
	std::string type = "speed";
	float start = 0.0f;		// 始まり（秒）
	float end = 0.0f;		// 終わり（秒）
	float easeIn = 0.5f;	// 入り（拍）
	float easeOut = 0.5f;	// 抜け（拍）
	float speed = 1.0f;		// speed：1=普通 0.5=半分 0=止まる -1=同じ速さで逆
	float from = -0.5f;		// rise（下から戻る）：始まりの瞬間の距離の倍率。-0.3=判定円の少し下
	float height = 1.0f;
	float wait = 0.5f;
	bool HasLane(int lane) const { return lane >= 0 && lane < 32 && ((lanes >> lane) & 1u) != 0u; }
};

namespace ChartGimmicks
{
	//保存読み込み
	void OnLoad(const nlohmann::json& j);	// LoadChart で JSON を読んだ直後に呼ぶ
	void Write(std::ostream& file);			// SaveChart の最後（"}" の前）に呼ぶ。先頭に , が付く

	//演出ウィンドウ
	//   noteTimes : ノーツの叩く時刻（ロングは先端）。逆走・止める の中にノーツがあるかの警告に使う
	void DrawPanel(const EditorTimeInfo& t, const std::vector<float>& noteTimes,
		const std::string& chartName, const std::filesystem::path& gameRoot, const std::function<bool()>& saveToGame);

	//タイムラインの上
	struct TimelineView
	{
		ImDrawList* draw = nullptr;
		float laneX0 = 0, laneX1 = 0;	// レーンの所（選んだ演出の始まりの線・色、置く前の線を出す）
		float colX0 = 0, colX1 = 0;		// 演出の列
		int laneCount = 6;
		float yTop = 0, yBottom = 0;
		bool hovered = false;			// 譜面の上にマウスがあるか
		std::function<float(float)> timeToY;
		std::function<float(float)> yToTime;
		std::function<float(float)> snap;	// グリッドに吸着
	};
	// 演出ノーツを描いて、クリック・ドラッグを受ける。マウスを使った（ドラッグ中・演出の列の上）なら true
	bool DrawTimeline(const TimelineView& v, const EditorTimeInfo& t);

	bool CapturesMouse();					// 演出ノーツをドラッグしている間 true
	bool SelectedStart(float* outStart);	// 演出を選んでいれば、その始まりの秒
	std::vector<EditorGimmick>& Items();
}
