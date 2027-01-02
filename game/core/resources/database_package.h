#pragma once
#include "core/resources/game_path.h"
#include "core/resources/gameplay_database.h"
#include "core/resources/package.h"
#include <cerrno>
#include <fstream>

namespace pal4::portable::detail {
// All database clients must agree with the importer's case-insensitive lookup.
// Keep the error boundary inside the resource read, not around save validation.
template<class Parse>
auto ReadDatabaseMember(const std::filesystem::path& game_data, std::string_view member,
                        Parse parse, std::size_t limit=64u*1024u*1024u) {
    const auto context = [&]{ return "database.cpk/" + std::string(member) + ": "; };
    try {
        const auto path=ResolveOriginalPath(game_data/"database.cpk");
        const auto status=std::filesystem::status(path);
        if(!std::filesystem::exists(status))
            throw DatabaseRecordError(context()+"package missing");
        if(!std::filesystem::is_regular_file(status))
            throw DatabaseRecordError(context()+"not a regular file");
        std::vector<std::uint8_t> bytes;
        {
            errno=0;
            std::ifstream input(path,std::ios::binary);
            if(!input) {
                const int reason=errno;
                throw DatabaseRecordError(context()+"cannot open package"+
                    (reason ? " errno="+std::to_string(reason) : std::string{}));
            }
            PackageReader package(input);
            bytes=package.Read(member,limit);
        }
        return parse(bytes);
    } catch(const DatabaseRecordError&) {
        throw; // Preserve table, row and field diagnostics.
    } catch(const std::filesystem::filesystem_error& error) {
        throw DatabaseRecordError(context()+error.code().message());
    } catch(const std::runtime_error& error) {
        throw DatabaseRecordError(context()+error.what());
    } catch(const std::length_error& error) {
        throw DatabaseRecordError(context()+error.what());
    }
}
}
