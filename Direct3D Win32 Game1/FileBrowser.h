#pragma once
#include <functional>
#include <string>

namespace FileBrowser
{
	struct Actions
	{
		std::function<void(const std::string&)> openChart;	//•ˆ–Ê‚ðŠJ‚­
		std::function<bool()> saveChart;
		std::function<void(const std::string&)> setAudio;
	};

	void DrawPanel(const std::string& currentChart, const std::string& currentAudio, const Actions& actions);
};

