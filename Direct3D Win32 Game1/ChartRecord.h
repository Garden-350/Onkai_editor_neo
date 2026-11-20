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
	void Stop();
	int Stop(const Frame& f, std::vector<Note>& notes);
	bool IsRecording();

	void Update(const Frame& f);

	constexpr float kLong = 0.5f;	//これより長く押してたらロングと認識
}

