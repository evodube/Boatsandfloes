// Boats and Floes - boats and ice floes that react to your weight.
// Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#include "Split.h"

#include "Floaters.h"
#include "Settings.h"

#include "../nif/Nif.h"

namespace Split
{
	namespace
	{
		// bump when the split meshes would come out differently: every copy is remade
		constexpr std::uint32_t kSplitterVersion = 5;
		constexpr float         kUnits = 69.991249f;  // game units per metre

		const std::filesystem::path kFolder = "Data/meshes/BoatsAndFloes/Split";
		const std::filesystem::path kRecords = kFolder / "cache.txt";
		constexpr const char*       kModelPrefix = "BoatsAndFloes\\Split\\";

		struct Record
		{
			std::uint64_t hash{ 0 };
			std::uint32_t version{ 0 };
			int           pieces{ 0 };  // 0: not split
			std::string   why;
		};

		std::string Lower(std::string a_s)
		{
			for (auto& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		}

		// model path -> what its copy was made from (tab-separated: path, hash, splitter version, pieces, why not)
		std::map<std::string, Record> ReadRecords()
		{
			std::map<std::string, Record> records;
			std::ifstream                 in(kRecords);
			for (std::string line; std::getline(in, line);) {
				std::vector<std::string> f;
				std::size_t              start = 0;
				for (std::size_t tab; (tab = line.find('\t', start)) != std::string::npos; start = tab + 1) {
					f.push_back(line.substr(start, tab - start));
				}
				f.push_back(line.substr(start));
				if (f.size() < 4) {
					continue;
				}
				try {
					records[f[0]] = { std::stoull(f[1], nullptr, 16), static_cast<std::uint32_t>(std::stoul(f[2])), std::stoi(f[3]), f.size() > 4 ? f[4] : "" };
				} catch (...) {
				}
			}
			return records;
		}

		void WriteRecords(const std::map<std::string, Record>& a_records)
		{
			std::error_code ec;
			std::filesystem::create_directories(kFolder, ec);
			std::ofstream out(kRecords, std::ios::trunc);
			out << "# Boats and Floes's split floe meshes: what each was made from. Delete this file to have them all remade.\n";
			for (const auto& [path, r] : a_records) {
				out << path << '\t' << std::format("{:016x}", r.hash) << '\t' << r.version << '\t' << r.pieces << '\t' << r.why << '\n';
			}
		}

		bool WriteFile(const std::filesystem::path& a_path, const std::vector<std::uint8_t>& a_data)
		{
			std::error_code ec;
			std::filesystem::create_directories(a_path.parent_path(), ec);
			std::ofstream out(a_path, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(a_data.data()), static_cast<std::streamsize>(a_data.size()));
			out.close();
			return static_cast<bool>(out);
		}
	}

	std::optional<std::vector<std::uint8_t>> ReadGameFile(const std::string& a_path)
	{
		RE::BSResourceNiBinaryStream stream(a_path);
		if (!stream.good()) {
			return std::nullopt;
		}
		if (!stream.stream) {
			return std::nullopt;
		}
		// exactly the file's own bytes (its size from the stream), so the same mesh always hashes the same
		const std::size_t total = stream.stream->totalSize;
		if (total == 0 || total > (64u << 20)) {
			return std::nullopt;
		}
		std::vector<std::uint8_t> data(total);
		std::size_t               got = 0;
		while (got < total) {
			std::uint64_t n = 0;
			if (stream.stream->DoRead(data.data() + got, total - got, n) != RE::BSResource::ErrorCode::kNone || n == 0) {
				break;
			}
			got += static_cast<std::size_t>((std::min<std::uint64_t>)(n, total - got));
		}
		if (got != total) {
			return std::nullopt;
		}
		return data;
	}

	void Run()
	{
		const auto& s = Settings::Get();
		if (!s.splitFields || !s.ice) {
			SKSE::log::info("Floe fields aren't split (SplitFields = 0 or ice off): each field floats as one, if at all");
			return;
		}
		const auto data = RE::TESDataHandler::GetSingleton();
		if (!data) {
			return;
		}

		// the ice models, and the base objects using each
		std::map<std::string, std::vector<RE::TESModel*>> byModel;
		auto                                              consider = [&](RE::TESBoundObject* a_obj) {
            const auto kind = Floaters::KindOf(a_obj);
            if (!kind || *kind != floatsim::Kind::kIce) {
                return;
            }
            if (const auto model = a_obj->As<RE::TESModel>()) {
                std::string path = Lower(model->GetModel() ? model->GetModel() : "");
                if (path.rfind("meshes\\", 0) == 0 || path.rfind("meshes/", 0) == 0) {
                    path.erase(0, 7);
                }
                if (!path.empty() && path.rfind(Lower(kModelPrefix), 0) != 0) {
                    byModel[path].push_back(model);
                }
            }
		};
		// The untyped arrays, cast form by form: GetFormArray<T>() only reinterprets the game's TESForm* array, and in a
		// BGSMovableStatic the form sits 0x20 bytes in (after TESFullName and BGSDestructibleObjectForm), so its
		// pointers were 0x20 off; reading a movable static's form type through them read junk, and now and then crashed
		// at data loaded
		for (const auto type : { RE::FormType::Static, RE::FormType::MovableStatic, RE::FormType::Activator }) {
			for (auto* form : data->GetFormArray(type)) {
				if (const auto obj = form ? form->As<RE::TESBoundObject>() : nullptr) {
					consider(obj);
				}
			}
		}

		const auto start = std::chrono::steady_clock::now();
		auto       records = ReadRecords();
		bool       changed = false;
		int        made = 0, kept = 0, fields = 0;
		for (const auto& [path, models] : byModel) {
			const auto source = ReadGameFile("meshes\\" + path);
			if (!source) {
				SKSE::log::info("Can't read meshes\\{} to split it", path);
				continue;
			}
			const auto hash = nif::Hash(*source);
			const auto copy = kFolder / path;
			Record     record;
			const auto it = records.find(path);
			if (it != records.end() && it->second.hash == hash && it->second.version == kSplitterVersion && (it->second.pieces == 0 || std::filesystem::exists(copy))) {
				record = it->second;
				kept += record.pieces > 0;
			} else {
				record = { hash, kSplitterVersion, 0, "" };
				nif::File   mesh;
				std::string why;
				if (!nif::Read(*source, mesh, why)) {
					record.why = why;
				} else {
					nif::File  split;
					const auto r = nif::SplitIntoPieces(mesh, split, s.minLength * kUnits);
					if (!r.split) {
						record.why = r.why;
					} else if (!WriteFile(copy, nif::Write(split))) {
						record.why = "couldn't write the copy";
					} else {
						record.pieces = r.pieces;
						++made;
						if (r.single) {
							SKSE::log::info("Parted the floe in meshes\\{} from the chips of ice round it (they stay put; {} objects use it)", path, models.size());
						} else {
							SKSE::log::info("Split meshes\\{} into {} slabs{} ({} objects use it)", path, r.pieces,
								r.flat ? std::format(" ({} too flat to stand on left as they are)", r.flat) : "", models.size());
						}
					}
				}
				if (record.pieces == 0) {
					SKSE::log::info("meshes\\{} isn't split: {}", path, record.why);
					std::error_code ec;
					std::filesystem::remove(copy, ec);  // one made before, by an older splitter or from another mesh
				}
				records[path] = record;
				changed = true;
			}
			if (record.pieces > 0) {
				const auto model = kModelPrefix + path;
				for (auto* m : models) {
					m->SetModel(model.c_str());
				}
				++fields;
			}
		}
		if (changed) {
			WriteRecords(records);
		}
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
		SKSE::log::info("Floe fields: {} split into slabs ({} made now, {} from before), of {} ice models, in {} ms", fields, made, kept, byModel.size(), ms);
	}
}
