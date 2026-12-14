// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include "Floaters.h"
#include "Menu.h"
#include "Settings.h"
#include "Split.h"

namespace
{
	// PlayerCharacter::Update runs once a frame while the game isn't paused (SE/AE vtable slot 0xAD)
	struct PlayerUpdate
	{
		static void thunk(RE::PlayerCharacter* a_player, float a_delta)
		{
			func(a_player, a_delta);
			Floaters::Update(a_delta);
		}
		static inline REL::Relocation<decltype(thunk)> func;

		static void Install()
		{
			REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
			func = vtbl.write_vfunc(0xAD, thunk);
		}
	};

	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= "BoatsAndFloes.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
		spdlog::set_pattern("[%H:%M:%S.%e] [%l] %v");
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostLoad:
			Menu::Register();
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			Split::Run();  // before any cell loads
			PlayerUpdate::Install();
			SKSE::log::info("Ready: boats {}, ice floes {}, other people and creatures {}", Settings::Get().boats ? "on" : "off",
				Settings::Get().ice ? "on" : "off", Settings::Get().npcs ? "count" : "don't count");
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			// put everything back before the world goes (nothing of ours is in the save, this is just tidy)
			Floaters::Reset();
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();
	SKSE::log::info("Boats and Floes {} loaded (game {})", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string("."sv),
		REL::Module::get().version().string("."sv));

#if !defined(ENABLE_SKYRIM_VR)
	if (REL::Module::IsVR()) {
		SKSE::log::error("This is the SE/AE build of Boats and Floes: Skyrim VR needs the VR download");
		return false;
	}
#endif

	Settings::Load();
	if (!Settings::Get().enabled) {
		SKSE::log::info("Turned off in BoatsAndFloes.ini (it can be turned on from the SKSE Menu Framework page)");
	}
	if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
		SKSE::log::error("Could not register with the SKSE messaging interface");
		return false;
	}
	return true;
}
