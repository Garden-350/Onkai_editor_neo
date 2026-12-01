#pragma once

//増やしたり切ったりするためのウィンドウ

#include <functional>
#include <ostream>
#include <vector>
#include <SimpleMath.h>
#include "json.hpp"
#include "ChartExtras.h"
#include "LaneShow.h"

namespace ChartLanes
{
	struct NotePreview
	{
		int key = 0;	//0=s~5=L
		float spawn = 0.0f;	//出てくる秒
		float hit = 0.0f;	//判定の秒　ロングは先端が届く秒
		float end = 0.0f;	//ロングの終わり
	};

	//エディターからもらうもの
	struct Host
	{
		EditorTimeInfo time;
		bool playing = false;
		//その時刻の判定円
		std::function<DirectX::SimpleMath::Vector3(int key, float t)> judgeAt;
		//時刻を変える（止まっているときだけ呼ばれる）
		std::function<void(float t)> seek;
		//本番のカメラ
		std::function<bool(float t, DirectX::SimpleMath::Vector3& eye, DirectX::SimpleMath::Vector3& target)> cameraAt;
		//ノーツを見るときだけ呼ばれる
		std::function<void(std::vector<NotePreview>& out)> notes;
	};

	void OnLoad(const nlohmann::json& j);	//LoadChartでJSONを読んだ直後に呼ぶ
	void Write(std::ostream& file);	//SaveChartの最後に呼ぶ。書くときは先頭に","

	//ウィンドウ
	void DrawPanel(const Host& file);	//中心「レーン」
	void DrawListPanel(const Host& h);	//右「レーン一覧」

	bool WantsKeyboard();	//レーンの窓を触っている間はtrue
	std::vector<LaneShow::Lane>& Lanes();
	int DirAt(int key, const EditorTimeInfo& t, float sec);	// 0=奥 1=上 2=右 3=左（tracks と「上から」カメラから）
}

