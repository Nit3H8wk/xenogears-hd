#pragma once

// The HD pack read in place from one zip, in place of a folder of hundreds of thousands of files.
//
// The zip holds the pictures (<upload>-<palette>.png / .bc7) stored, not compressed ("Store": the pictures are already
// compressed, and a stored entry is read with one seek). Zip64 is read (the pack is far past 4 GB and 65535 files).
// Names are taken without their folder, so a zip made from the folder or from the folder's content both work.
//
// Header only: every program that includes xeno_session.cpp gets it without a change to the build.
//
// A picture's path is "<zip file>/<picture name>": FSession::SetPack(<zip file>) registers the zip and the readers
// (ReadPackZipFile) look a path up in the registered zips before going to the disk.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace Xeno
{
	class FPackZip
	{
	public:
		/** Opens the zip and reads its index. Empty when it is usable, else what is wrong. */
		std::string Open(const std::string& ZipPath)
		{
			Entries.clear();
			Skipped = 0;
			File.close();
			File.clear();
			File.open(std::filesystem::u8path(ZipPath), std::ios::binary);
			if (!File)
			{
				return "pack zip unreadable: " + ZipPath;
			}
			File.seekg(0, std::ios::end);
			const uint64_t Length = static_cast<uint64_t>(File.tellg());
			if (Length < 22)
			{
				return "not a zip: " + ZipPath;
			}

			// End of central directory: the last 22 + comment bytes; the comment is at most 65535.
			const uint64_t TailSize = std::min<uint64_t>(Length, 22 + 65535);
			std::vector<uint8_t> Tail(static_cast<std::size_t>(TailSize));
			if (!ReadAt(Length - TailSize, Tail.data(), Tail.size()))
			{
				return "pack zip cut short: " + ZipPath;
			}
			std::size_t End = Tail.size();
			for (std::size_t At = Tail.size() - 22 + 1; At-- > 0;)
			{
				if (U32(&Tail[At]) == 0x06054b50 && At + 22 + U16(&Tail[At + 20]) == Tail.size())
				{
					End = At;
					break;
				}
			}
			if (End == Tail.size())
			{
				return "not a zip (no end record): " + ZipPath;
			}
			uint64_t Total = U16(&Tail[End + 10]);
			uint64_t DirectorySize = U32(&Tail[End + 12]);
			uint64_t DirectoryAt = U32(&Tail[End + 16]);
			const uint64_t EndAt = Length - TailSize + End;
			if ((Total == 0xFFFF || DirectorySize == 0xFFFFFFFFull || DirectoryAt == 0xFFFFFFFFull) && EndAt >= 20)
			{
				// Zip64: the locator just before the end record points at the zip64 end record.
				uint8_t Locator[20];
				uint8_t Record[56];
				if (ReadAt(EndAt - 20, Locator, sizeof(Locator)) && U32(Locator) == 0x07064b50 && ReadAt(U64(Locator + 8), Record, sizeof(Record))
					&& U32(Record) == 0x06064b50)
				{
					Total = U64(Record + 32);
					DirectorySize = U64(Record + 40);
					DirectoryAt = U64(Record + 48);
				}
				else
				{
					return "pack zip: zip64 end record unreadable: " + ZipPath;
				}
			}
			if (DirectoryAt > Length || DirectorySize > Length - DirectoryAt || DirectorySize > (1ull << 30))
			{
				return "pack zip: bad directory: " + ZipPath;
			}

			std::vector<uint8_t> Directory(static_cast<std::size_t>(DirectorySize));
			if (!ReadAt(DirectoryAt, Directory.data(), Directory.size()))
			{
				return "pack zip: directory cut short: " + ZipPath;
			}
			Entries.reserve(static_cast<std::size_t>(std::min<uint64_t>(Total, 4000000)));
			std::size_t At = 0;
			while (At + 46 <= Directory.size() && U32(&Directory[At]) == 0x02014b50)
			{
				const uint8_t* Head = &Directory[At];
				const uint16_t Flags = U16(Head + 8), Method = U16(Head + 10);
				uint64_t Packed = U32(Head + 20), Size = U32(Head + 24), Local = U32(Head + 42);
				const std::size_t NameLength = U16(Head + 28), ExtraLength = U16(Head + 30), CommentLength = U16(Head + 32);
				if (At + 46 + NameLength + ExtraLength + CommentLength > Directory.size())
				{
					break;
				}
				const char* Name = reinterpret_cast<const char*>(Head + 46);
				if (const uint8_t* Extra = Head + 46 + NameLength; Packed == 0xFFFFFFFFull || Size == 0xFFFFFFFFull || Local == 0xFFFFFFFFull)
				{
					// Zip64 extra field (id 1): the 64-bit values of the fields that overflowed, in this order.
					for (std::size_t Field = 0; Field + 4 <= ExtraLength;)
					{
						const std::size_t Id = U16(Extra + Field), Length16 = U16(Extra + Field + 2);
						if (Id == 1 && Field + 4 + Length16 <= ExtraLength)
						{
							const uint8_t* Value = Extra + Field + 4;
							std::size_t Left = Length16;
							for (uint64_t* Wanted : {&Size, &Packed, &Local})
							{
								const uint64_t Overflowed = Wanted == &Size ? U32(Head + 24) : Wanted == &Packed ? U32(Head + 20) : U32(Head + 42);
								if (Overflowed == 0xFFFFFFFFull && Left >= 8)
								{
									*Wanted = U64(Value);
									Value += 8;
									Left -= 8;
								}
							}
						}
						Field += 4 + Length16;
					}
				}
				At += 46 + NameLength + ExtraLength + CommentLength;

				if (NameLength == 0 || Name[NameLength - 1] == '/')
				{
					continue;
				}
				std::string Base(Name, NameLength);
				if (const std::size_t Slash = Base.find_last_of("/\\"); Slash != std::string::npos)
				{
					Base.erase(0, Slash + 1);
				}
				if (!(EndsWith(Base, ".png") || EndsWith(Base, ".bc7")))
				{
					continue;
				}
				if (Method != 0 || (Flags & 1) != 0 || Packed != Size)
				{
					++Skipped;
					continue;
				}
				Entries.emplace(std::move(Base), FEntry{Local, Size});
			}

			if (Entries.empty())
			{
				return Skipped > 0 ? "pack zip: its pictures are compressed or encrypted; make it with the Store method (tools/make_pack_zip.py): " + ZipPath
								   : "pack zip: no picture (.png, .bc7) in it: " + ZipPath;
			}
			return {};
		}

		int Pictures() const { return static_cast<int>(Entries.size()); }

		/** Entries that are not stored (compressed or encrypted): they are missing from the pack. */
		int SkippedEntries() const { return Skipped; }

		/** Calls Visit(file name) for each picture. */
		void ForEachName(const std::function<void(const std::string&)>& Visit) const
		{
			for (const auto& Entry : Entries)
			{
				Visit(Entry.first);
			}
		}

		/** The bytes of a picture by its file name; false when it is not in the zip. Safe from several threads. */
		bool Read(const std::string& Name, std::vector<uint8_t>& Out) const
		{
			const auto Found = Entries.find(Name);
			if (Found == Entries.end())
			{
				return false;
			}
			const std::lock_guard<std::mutex> Lock(FileLock);
			uint8_t Head[30];
			if (!ReadAt(Found->second.Header, Head, sizeof(Head)) || U32(Head) != 0x04034b50)
			{
				return false;
			}
			const uint64_t Data = Found->second.Header + 30 + U16(Head + 26) + U16(Head + 28);
			Out.resize(static_cast<std::size_t>(Found->second.Size));
			return Out.empty() || ReadAt(Data, Out.data(), Out.size());
		}

	private:
		struct FEntry
		{
			uint64_t Header = 0;
			uint64_t Size = 0;
		};

		static uint16_t U16(const uint8_t* P) { return static_cast<uint16_t>(P[0] | P[1] << 8); }
		static uint32_t U32(const uint8_t* P) { return static_cast<uint32_t>(U16(P)) | static_cast<uint32_t>(U16(P + 2)) << 16; }
		static uint64_t U64(const uint8_t* P) { return static_cast<uint64_t>(U32(P)) | static_cast<uint64_t>(U32(P + 4)) << 32; }

		static bool EndsWith(const std::string& Text, const char* Ending)
		{
			const std::size_t Length = std::char_traits<char>::length(Ending);
			return Text.size() >= Length && Text.compare(Text.size() - Length, Length, Ending) == 0;
		}

		bool ReadAt(uint64_t At, void* Into, std::size_t Bytes) const
		{
			File.clear();
			File.seekg(static_cast<std::streamoff>(At));
			File.read(static_cast<char*>(Into), static_cast<std::streamsize>(Bytes));
			return static_cast<bool>(File);
		}

		std::unordered_map<std::string, FEntry> Entries;
		int Skipped = 0;
		mutable std::ifstream File;
		mutable std::mutex FileLock;
	};

	namespace PackZipDetail
	{
		struct FRegistry
		{
			std::mutex Lock;
			std::unordered_map<std::string, std::shared_ptr<const FPackZip>> Zips;
			std::atomic<bool> bAny{false};
		};

		inline FRegistry& Registry()
		{
			static FRegistry Instance;
			return Instance;
		}
	}

	/** Whether a path names a zip file (by its extension). */
	inline bool IsPackZipPath(const std::string& Path)
	{
		if (Path.size() < 4)
		{
			return false;
		}
		std::string Ending = Path.substr(Path.size() - 4);
		std::transform(Ending.begin(), Ending.end(), Ending.begin(), [](unsigned char C) { return static_cast<char>(C >= 'A' && C <= 'Z' ? C + 32 : C); });
		return Ending == ".zip";
	}

	/** Opens a pack zip and registers it under its path (a picture's path is then "<ZipPath>/<name>"). Empty when it is usable. */
	inline std::string OpenPackZip(const std::string& ZipPath, std::shared_ptr<const FPackZip>& Opened)
	{
		auto Zip = std::make_shared<FPackZip>();
		if (const std::string Error = Zip->Open(ZipPath); !Error.empty())
		{
			return Error;
		}
		PackZipDetail::FRegistry& Registry = PackZipDetail::Registry();
		const std::lock_guard<std::mutex> Lock(Registry.Lock);
		Registry.Zips[ZipPath] = Zip;
		Registry.bAny = true;
		Opened = Zip;
		return {};
	}

	/**
	 * A picture from a registered zip. bInZip says the path is under a zip (then a false result is a picture missing from
	 * it, not a file to look for on the disk); it is false for every other path, which is left to the caller.
	 */
	inline bool ReadPackZipFile(const std::string& Path, std::vector<uint8_t>& Out, bool& bInZip)
	{
		bInZip = false;
		PackZipDetail::FRegistry& Registry = PackZipDetail::Registry();
		if (!Registry.bAny)
		{
			return false;
		}
		const std::size_t Slash = Path.find_last_of('/');
		if (Slash == std::string::npos)
		{
			return false;
		}
		std::shared_ptr<const FPackZip> Zip;
		{
			const std::lock_guard<std::mutex> Lock(Registry.Lock);
			const auto Found = Registry.Zips.find(Path.substr(0, Slash));
			if (Found == Registry.Zips.end())
			{
				return false;
			}
			Zip = Found->second;
		}
		bInZip = true;
		return Zip->Read(Path.substr(Slash + 1), Out);
	}
}
