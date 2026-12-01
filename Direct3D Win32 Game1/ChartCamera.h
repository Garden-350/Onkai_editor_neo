#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <ostream>
#include <vector>
#include "json.hpp"
#include "ChartExtras.h"

struct ImDrawList;

//カメラの動き１つ
struct EditorCameraShot
{
	std::string preset = "far";	//行先の名前
	float start = 0.0f;	//動き始める秒数
	float end = 0.0f;	//到着
	float eye[3] = { 0.0f,630.0f,-880.0f };	//customのときのカメラの位置
	float target[3] = { 0.0f,-480.0f,290.0f };	//customの時の見る先
};

namespace ChartCamera
{
	void OnLoad(const nlohmann::json& j, const EditorTimeInfo& t);	//loadchartでjsonを読んだ直後に呼ぶ
	void Write(std::ostream& file);	//savechartの最後に呼ぶ。先頭に,が付く

	//カメラウィンドウ
	void DrawPanel(const EditorTimeInfo& t, const std::string& chartName,
		const std::filesystem::path& gameRoot, const std::function<bool()>& saveToGame);

	//譜面の上
	struct TimeLineView
	{
		ImDrawList* draw = nullptr;
		float laneX0 = 0, laneX1 = 0;	//レーンのところ（一番左のレーンの左の端に帯を出す）
		float yTop = 0, yBottom = 0;
		bool hovered = false;	//譜面の上にマウスがあるか
		int laneCount = 6;	//レーンの数。4に変えるときに変えれるようにしてもいいかも
		std::function<float(float)> timeToY;
		std::function<float(float)> yToTime;
		std::function<float(float)> snap;	//グリッドに吸着
	};
	bool DrawTimeLine(const TimeLineView& v, const EditorTimeInfo& t);

	bool SelectedStart(float* outStart);	//カメラを選んでいればその動きの初めの秒数
	std::vector<EditorCameraShot>& Items();
}

