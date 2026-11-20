#pragma once
//音ズレ測定のウィンドウ
//XAudio,ADX,自作を選んで２つの方法で音のずれを測定
#include <filesystem>

namespace LatencyLab
{
	void DrawPanel(const std::filesystem::path& gameRoot);	//Renderの中で毎フレーム回す
	bool CapturesKeys();	//測定の窓を触っている間true エディターのSpaceを止める
	void Shutdown();	//終わるときにお片付け
	float SavedOffsetSec();	//音ズレ測定　Bの結果。測っていなければ0
}

