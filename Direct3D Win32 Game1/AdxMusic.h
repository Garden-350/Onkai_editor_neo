#pragma once
// ============================================================
// 使い方
//   AdxMusic::Init();                    // 起動したときに 1 回
//   AdxMusic::Update();                  // 毎フレーム 1 回
//   AdxMusic::Load("asset/bgm/a.wav");   // 曲を決める（すぐには読まない）
//   AdxMusic::Play(12.5f);               // 12.5 秒から鳴らす
//   float t = AdxMusic::GetTime();       // 今の再生位置（秒）。まだ鳴っていなければ -1
//   AdxMusic::Finalize();                // 終わるときに 1 回
// ============================================================
#include <string>

namespace AdxMusic
{
	bool Init();							// ライブラリの準備（失敗したら false。そのときは何もしない）
	bool IsReady();							// Init が成功しているか
	void Finalize();						// 後片付け
	void Update();							// 毎フレーム呼ぶ（ADX の中の処理を進める）

	bool Load(const std::string& path);		// 鳴らす曲を決める（.wav / .hca / .adx。それ以外は false）
	void Unload();							// 曲なしにする
	bool IsLoaded();						// ADX で鳴らせる曲が決まっているか

	void Play(float fromSec);				// fromSec 秒から鳴らす（鳴っていたら止めてから）
	void Stop();
	void Pause(bool on);					// true で一時停止、false で再開
	bool IsPlaying();						// 鳴っている（または鳴らす準備中）か

	float GetTime();						// 音に合わせた再生位置（秒）。鳴っていない・準備中は -1
	void SetVolume(float volume);			// 0〜1
}
