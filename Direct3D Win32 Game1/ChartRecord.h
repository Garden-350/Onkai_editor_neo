#pragma once
#include <vector>
#include <functional>
#include "Note.h"
#include "PatternTool.h"

struct ImDrawList;

namespace ChartRecord
{
	struct Frame
	{
		bool playing = false;
		float musicTime = 0.0f;
		float latencySec = 0.0f;	//自分が入力した音がどれだけずれてるか
		std::function<float(float)> snap;	//ノーツをグリッドに吸着させる
		PatternTool::Context ctx;
	};

	void Start();
	int Stop(const Frame& f, std::vector<Note>& notes);
	bool IsRecording();
	bool DrawButton(float size);	//ボタンを描く
	bool ConsumeClick();	//ボタンが押されていたらtrueを返す。絵を変えるために大切

	int Update(const Frame& f, std::vector<Note>& notes);

	constexpr float kLong = 0.5f;	//これより長く押してたらロングと認識
}

