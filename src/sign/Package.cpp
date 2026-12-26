#include "sign/Package.h"

#include "core/Paths.h"
#include "core/Text.h"
#include "msi/Cabinet.h"
#include "msi/MsiHandle.h"
#include "sign/Detect.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

struct MediaRow {
    int diskId = 0;
    std::string cabinet;  // "#name" = embedded stream
};

std::vector<MediaRow> mediaRows(MSIHANDLE db) {
    std::vector<MediaRow> out;
    msi::Handle view;
    if (MsiDatabaseOpenViewW(db, L"SELECT `DiskId`, `Cabinet` FROM `Media`", view.put()) != ERROR_SUCCESS) return out;
    if (MsiViewExecute(view.get(), 0) != ERROR_SUCCESS) return out;
    for (;;) {
        msi::Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        out.push_back({MsiRecordGetInteger(rec.get(), 1), msi::recordString(rec.get(), 2)});
    }
    return out;
}

/// Writes the binary field of every row of `query` (key, data) to files in `dir`; returns key -> path.
std::map<std::string, std::string> saveStreams(MSIHANDLE db, const wchar_t* query, const fs::path& dir) {
    std::map<std::string, std::string> out;
    msi::Handle view;
    if (MsiDatabaseOpenViewW(db, query, view.put()) != ERROR_SUCCESS) return out;
    if (MsiViewExecute(view.get(), 0) != ERROR_SUCCESS) return out;
    std::error_code ec;
    fs::create_directories(dir, ec);
    size_t n = 0;
    for (;;) {
        msi::Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        std::string name = msi::recordString(rec.get(), 1);
        auto path = dir / std::to_string(++n);
        std::ofstream f(path, std::ios::binary);
        char buf[65536];
        for (;;) {
            DWORD size = sizeof buf;
            if (MsiRecordReadStream(rec.get(), 2, buf, &size) != ERROR_SUCCESS || size == 0) break;
            f.write(buf, size);
        }
        out[name] = path.u8string();
    }
    return out;
}

std::vector<std::string> fileKeys(MSIHANDLE db) {
    std::vector<std::string> out;
    msi::Handle view;
    if (MsiDatabaseOpenViewW(db, L"SELECT `File` FROM `File`", view.put()) != ERROR_SUCCESS) return out;
    if (MsiViewExecute(view.get(), 0) != ERROR_SUCCESS) return out;
    for (;;) {
        msi::Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        out.push_back(msi::recordString(rec.get(), 1));
    }
    return out;
}

/// The path of the external cabinet `name` of the package. The job that signs did not build the package: a name that leads
/// to another folder, or a link, would have any file of this computer signed in place.
fs::path besidePackage(const std::string& msiPath, const std::string& name) {
    auto dir = fs::u8path(msiPath).parent_path();
    auto rel = replaceAll(name, "\\", "/");
    if (!isPathBelow(rel, true) || hasLinkBelow(dir, fs::u8path(rel)))
        throw FatalError("KOMPOU0427", "the external cabinet " + name + " of " + fs::u8path(msiPath).filename().u8string() +
                                           " is not a file in the folder of the package",
                         "The package is damaged, or made to have other files signed: do not sign it if it is not yours.");
    return (dir / fs::u8path(rel)).make_preferred();
}

/// The external cabinets of a package (paths next to it).
std::vector<std::pair<int, std::string>> externalCabinets(const std::string& msiPath) {
    std::vector<std::pair<int, std::string>> out;
    msi::Handle db;
    if (MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_READONLY, db.put()) != ERROR_SUCCESS) return out;
    for (auto& m : mediaRows(db.get()))
        if (!m.cabinet.empty() && m.cabinet[0] != '#') out.push_back({m.diskId, besidePackage(msiPath, m.cabinet).u8string()});
    return out;
}

/// The signer certificates of signed cabinets, one MsiDigitalCertificate id per distinct certificate.
bool cabinetCertificates(const std::vector<std::string>& cabinets, std::vector<std::pair<std::string, std::string>>& certs,
                         std::vector<std::string>& certOfCabinet, Diagnostics& d) {
    for (auto& cab : cabinets) {
        std::string der = signerCertificate(cabinetSignature(cab));
        if (der.empty()) {
            d.error("KOMPOU0420", fs::u8path(cab).filename().u8string(), "the signer certificate of the signed cabinet cannot be read",
                    "The cabinet's signature is not the PKCS#7 form Kompou reads. Check the signing tool, or set\n"
                    "signing.verifyExternalCabinets to false (Windows Installer then does not check the cabinets).");
            return false;
        }
        auto it = std::find_if(certs.begin(), certs.end(), [&](auto& c) { return c.second == der; });
        if (it == certs.end()) {
            certs.push_back({"KompouCabinetSigner" + std::to_string(certs.size() + 1), der});
            it = certs.end() - 1;
        }
        certOfCabinet.push_back(it->first);
    }
    return true;
}

bool signCabinets(const std::vector<std::string>& cabinets, Signer& signer, const ir::Signing& policy, Diagnostics& d, const Log& log) {
    if (cabinets.empty()) return true;
    log("signing " + std::to_string(cabinets.size()) + " external cabinet(s) with " + signer.name());
    SignContext ctx{Kind::Cab, policy.description, policy.url, true, false};
    if (!signer.sign(cabinets, ctx, d)) return false;
    bool ok = true;
    for (auto& c : cabinets)
        if (!hasSignature(c, Kind::Cab)) {
            d.error("KOMPOU0412", fs::u8path(c).filename().u8string(), "the cabinet is not signed after signing",
                    "The signing tool reported success but did not sign it; check its settings and output.");
            ok = false;
        }
    return ok;
}

/// Adds the signature rows to a finished package (`kompou sign --stage msi`).
bool addCabinetRows(const std::string& msiPath, const std::vector<std::pair<int, std::string>>& cabs, Diagnostics& d) {
    std::vector<std::string> paths;
    for (auto& c : cabs) paths.push_back(c.second);
    std::vector<std::pair<std::string, std::string>> certs;
    std::vector<std::string> certOf;
    if (!cabinetCertificates(paths, certs, certOf, d)) return false;
    auto fail = [&](const std::string& step) {
        d.error("KOMPOU0420", msiPath, "could not add the cabinet signatures to the package (" + step + ")",
                "Changing a finished package needs Windows Installer. On macOS and Linux sign in one step\n"
                "(kompou build --signing), which adds the rows while it builds, or set signing.verifyExternalCabinets to false.");
        return false;
    };
    msi::Handle db;
    if (MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_TRANSACT, db.put()) != ERROR_SUCCESS) return fail("open");
    auto exec = [&](const wchar_t* sql) {
        msi::Handle v;
        return MsiDatabaseOpenViewW(db.get(), sql, v.put()) == ERROR_SUCCESS && MsiViewExecute(v.get(), 0) == ERROR_SUCCESS;
    };
    if (MsiDatabaseIsTablePersistentW(db.get(), L"MsiDigitalCertificate") != MSICONDITION_TRUE &&
        !exec(L"CREATE TABLE `MsiDigitalCertificate` (`DigitalCertificate` CHAR(72) NOT NULL, `CertData` OBJECT NOT NULL "
              L"PRIMARY KEY `DigitalCertificate`)"))
        return fail("MsiDigitalCertificate");
    if (MsiDatabaseIsTablePersistentW(db.get(), L"MsiDigitalSignature") != MSICONDITION_TRUE &&
        !exec(L"CREATE TABLE `MsiDigitalSignature` (`Table` CHAR(32) NOT NULL, `SignObject` CHAR(72) NOT NULL, "
              L"`DigitalCertificate_` CHAR(72) NOT NULL, `Hash` OBJECT PRIMARY KEY `Table`, `SignObject`)"))
        return fail("MsiDigitalSignature");
    PrivateFolder scratch("certs");
    {
        msi::Handle view;
        if (MsiDatabaseOpenViewW(db.get(), L"SELECT `DigitalCertificate`, `CertData` FROM `MsiDigitalCertificate`", view.put()) !=
                ERROR_SUCCESS ||
            MsiViewExecute(view.get(), 0) != ERROR_SUCCESS)
            return fail("MsiDigitalCertificate view");
        for (auto& [id, der] : certs) {
            auto file = scratch.path / (id + ".cer");
            std::ofstream(file, std::ios::binary) << der;
            msi::Handle rec(MsiCreateRecord(2));
            MsiRecordSetStringW(rec.get(), 1, widen(id).c_str());
            MsiRecordSetStreamW(rec.get(), 2, file.wstring().c_str());
            if (MsiViewModify(view.get(), MSIMODIFY_ASSIGN, rec.get()) != ERROR_SUCCESS) return fail("certificate row");
        }
    }
    {
        msi::Handle view;
        if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Table`, `SignObject`, `DigitalCertificate_`, `Hash` FROM `MsiDigitalSignature`",
                                 view.put()) != ERROR_SUCCESS ||
            MsiViewExecute(view.get(), 0) != ERROR_SUCCESS)
            return fail("MsiDigitalSignature view");
        for (size_t i = 0; i < cabs.size(); ++i) {
            msi::Handle rec(MsiCreateRecord(4));
            MsiRecordSetStringW(rec.get(), 1, L"Media");
            MsiRecordSetStringW(rec.get(), 2, std::to_wstring(cabs[i].first).c_str());
            MsiRecordSetStringW(rec.get(), 3, widen(certOf[i]).c_str());
            if (MsiViewModify(view.get(), MSIMODIFY_ASSIGN, rec.get()) != ERROR_SUCCESS) return fail("signature row");
        }
    }
    if (MsiDatabaseCommit(db.get()) != ERROR_SUCCESS) return fail("commit");
    return true;
}

} // namespace

std::vector<std::string> packageCabinets(const std::string& msiPath) {
    std::vector<std::string> out;
    for (auto& c : externalCabinets(msiPath)) out.push_back(c.second);
    return out;
}

std::string packageProductName(const std::string& msiPath) {
    msi::Handle db;
    if (MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_READONLY, db.put()) != ERROR_SUCCESS) return {};
    msi::Handle view;
    if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Value` FROM `Property` WHERE `Property` = 'ProductName'", view.put()) != ERROR_SUCCESS)
        return {};
    if (MsiViewExecute(view.get(), 0) != ERROR_SUCCESS) return {};
    msi::Handle rec;
    if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) return {};
    return msi::recordString(rec.get(), 1);
}

bool signCabinetsBeforeWrite(const std::vector<std::string>& cabinets, msi::Database& db, Signer& signer,
                             const ir::Signing& policy, const std::string& workDir, Diagnostics& d, const Log& log) {
    if (!signCabinets(cabinets, signer, policy, d, log)) return false;
    if (!policy.verifyExternalCabinets) return true;
    std::vector<std::pair<std::string, std::string>> certs;
    std::vector<std::string> certOf;
    if (!cabinetCertificates(cabinets, certs, certOf, d)) return false;
    for (auto& [id, der] : certs) {
        auto file = fs::u8path(workDir) / (id + ".cer");
        std::ofstream(file, std::ios::binary) << der;
        db.table("MsiDigitalCertificate").add({{"DigitalCertificate", id}, {"CertData", msi::StreamSource{file.u8string()}}});
    }
    // The Media row of each cabinet, by its Cabinet column.
    auto& media = db.table("Media");
    size_t diskCol = 0, cabCol = 0;
    for (size_t i = 0; i < media.def.columns.size(); ++i) {
        if (media.def.columns[i].name == "DiskId") diskCol = i;
        if (media.def.columns[i].name == "Cabinet") cabCol = i;
    }
    for (size_t i = 0; i < cabinets.size(); ++i) {
        std::string name = fs::u8path(cabinets[i]).filename().u8string();
        for (auto& row : media.rows) {
            auto* cab = std::get_if<std::string>(&row[cabCol]);
            auto* disk = std::get_if<int>(&row[diskCol]);
            if (cab && disk && iequals(fs::u8path(*cab).filename().u8string(), name)) {
                db.table("MsiDigitalSignature")
                    .add({{"Table", std::string("Media")}, {"SignObject", std::to_string(*disk)}, {"DigitalCertificate_", certOf[i]}});
                break;
            }
        }
    }
    log("recorded the signer certificate of " + std::to_string(cabinets.size()) +
        " external cabinet(s) in MsiDigitalSignature (Windows Installer checks it)");
    return true;
}

bool signPackage(const std::string& msiPath, const Stage* stage, const ir::Signing& policy, Signer& signer, const Config& config,
                 const Secrets& secrets, bool cabinetsSigned, Diagnostics& d, const Log& log) {
    ir::Signing p = policy;
    if (p.description.empty()) p.description = packageProductName(msiPath);
    auto cabs = externalCabinets(msiPath);
    if (!cabinetsSigned && !cabs.empty()) {
        std::vector<std::string> paths;
        for (auto& c : cabs) paths.push_back(c.second);
        if (!signCabinets(paths, signer, p, d, log)) return false;
        if (p.verifyExternalCabinets) {
            if (!addCabinetRows(msiPath, cabs, d)) return false;
            log("recorded the signer certificate of " + std::to_string(cabs.size()) + " external cabinet(s) in MsiDigitalSignature");
        }
    }
    log("signing the package with " + std::string(signer.name()));
    // Kompou has just written the package: any signature it had is replaced.
    SignContext ctx{Kind::Msi, p.description, p.url, true, false};
    if (!signer.sign({msiPath}, ctx, d)) return false;
    return verifyPackage(msiPath, stage, config, secrets, d, log);
}

bool verifyPackage(const std::string& msiPath, const Stage* stage, const Config& config, const Secrets& secrets, Diagnostics& d,
                   const Log& log) {
    size_t errors = d.count(Severity::Error);
    std::string name = fs::u8path(msiPath).filename().u8string();
    if (!hasSignature(msiPath, Kind::Msi))
        d.error("KOMPOU0412", name, "the package is not signed",
                "The signing tool reported success but the package has no digital signature; check its settings and output.");
    else
        runVerifyCommand(config, msiPath, secrets, d, log);
    for (auto& [disk, cab] : externalCabinets(msiPath)) {
        if (!hasSignature(cab, Kind::Cab))
            d.error("KOMPOU0412", fs::u8path(cab).filename().u8string(), "the external cabinet is not signed",
                    "Sign the package with `kompou sign --stage msi`, which signs the cabinets next to it first.");
        else
            runVerifyCommand(config, cab, secrets, d, log);
    }
    if (!stage) {
        log("the files inside the package were not checked (pass --payload <staging folder> to check them)");
        return d.count(Severity::Error) == errors;
    }

    // The files inside the package, by content: every signed file of the plan is there in its signed form,
    // and no input that was to be signed is there unsigned.
    msi::Handle db;
    if (MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_READONLY, db.put()) != ERROR_SUCCESS) {
        d.error("KOMPOU0412", name, "the package cannot be opened to check its files", "Check that it is a Windows Installer package.");
        return false;
    }
    PrivateFolder scratch("verify");
    std::map<std::string, std::string> contents;  // sha256 -> what it is
    auto keys = fileKeys(db.get());
    std::map<std::string, std::string> targets;  // File key -> a file with a number: the key can be any path
    for (auto& k : keys) targets[k] = (scratch.path / "files" / std::to_string(targets.size() + 1)).u8string();
    std::error_code ec;
    fs::create_directories(scratch.path / "files", ec);
    auto streams = saveStreams(db.get(), L"SELECT `Name`, `Data` FROM `_Streams`", scratch.path / "streams");
    auto media = mediaRows(db.get());
    bool anyCabinet = false;
    for (auto& m : media) {
        if (m.cabinet.empty()) continue;
        anyCabinet = true;
        std::string cab = m.cabinet[0] == '#' ? (streams.count(m.cabinet.substr(1)) ? streams[m.cabinet.substr(1)] : std::string())
                                              : besidePackage(msiPath, m.cabinet).u8string();
        if (!cab.empty() && fs::is_regular_file(fs::u8path(cab), ec)) msi::extractFromCabinet(cab, targets);
    }
    for (auto& [key, path] : targets)
        if (fs::is_regular_file(fs::u8path(path), ec)) contents[sha256File(path)] = "File " + key;
    for (auto& [key, path] : saveStreams(db.get(), L"SELECT `Name`, `Data` FROM `Binary`", scratch.path / "binary"))
        contents[sha256File(path)] = "Binary " + key;

    std::set<std::string> skipped;  // inputs left unsigned on purpose (excluded, already signed, ...)
    for (auto& e : stage->entries)
        if (e.action == Action::Skip && !e.sourceSha256.empty()) skipped.insert(e.sourceSha256);
    size_t checked = 0;
    for (auto& e : stage->entries) {
        if (e.action == Action::Skip) continue;
        if (e.item.origin == Origin::File && !anyCabinet) continue;  // uncompressed layout: the files are next to the package
        if (!contents.count(e.signedSha256)) {
            d.error("KOMPOU0412", e.item.id, "the signed " + e.item.display + " is not in the package",
                    "The package was not built from this staging folder. Build it with --payload <staging folder>.");
            continue;
        }
        if (contents.count(e.sourceSha256) && !skipped.count(e.sourceSha256)) {
            d.error("KOMPOU0412", e.item.id, "the package contains " + e.item.display + " unsigned (" + contents[e.sourceSha256] + ")",
                    "The package was not built from the signed files. Build it with --payload <staging folder>.");
            continue;
        }
        ++checked;
    }
    if (d.count(Severity::Error) == errors)
        log("verified the package signature and " + std::to_string(checked) + " signed file(s) inside it");
    return d.count(Severity::Error) == errors;
}

} // namespace kompou::sign
