#pragma once
//音ズレ測定用：XAudio/ADX/あれば自作でそれぞれ測定
//QPC秒(QueryPerfromanceCounterをパソコンの起動からの秒にしたもの。NowSec()で揃える)
//簡単な説明
//ClickHeardAt();クリック音がスピーカーから出た時刻
//HeardTrackSec();今スピーカーから出ているところがトラックの何秒目か

#include <memory>
#include <string>
#include<vector>

double NowSec();	//今の時刻（QPC秒）

//音を作成（モノラル・-1~1のfloat）
std::vector<float> MakeClickSound(int rate, float seconds);	//頭にクリック（25ms）後ろは無音
std::vector<float> MakeMetronome(int rate, float bpm, int beats, float leadSec);	//leadSec秒の無音のあと、拍の頭にクリック

class LabAudio
{
public:
	virtual ~LabAudio() = default;
	virtual const char* Name() const = 0;
	bool Ok() const { return m_Error.empty(); }	//使える？
	const std::string& Error() const { return m_Error; }	//使えない理由を表示できたら表示する

	//A:押して鳴らす
	virtual void PlayClick() = 0;	//押した瞬間を鳴らす
	virtual double ClickHeardAt() = 0;	//最後のクリックが聞こえた時刻。わからんかったら-1

	//B:合わせて押す（音ゲーのタイミング調整）
	virtual int TrackRate() const = 0;	//トラックを作るときのサンプリング周波数
	virtual void PlayTrack(const std::vector<float>& mono) = 0;	//メトロノームを頭から
	virtual void StopTrack() = 0;
	virtual double HeardTrackSec() = 0;	//今聞こえているところ（トラックの何秒目か）。まだなら-1

	//参考：ライブラリが言う「音を出すまでの遅れ（ms）」わからんかったら-1
	virtual double ReportedLatencyMs() = 0;

protected:
	std::string m_Error;
};

std::unique_ptr<LabAudio> CreateLabXAudio2();
std::unique_ptr<LabAudio> CreateLabAdx();
std::unique_ptr<LabAudio> CreateLabWasapi();	//自作があったらここで使う

