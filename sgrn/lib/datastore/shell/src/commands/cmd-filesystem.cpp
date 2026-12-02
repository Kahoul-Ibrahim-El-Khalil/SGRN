// cmd-filesystem.cpp — remote filesystem navigation and transfer commands.
#include "../shell-common.hpp"
namespace sgrn::datastore::shell
{

Result<void> DatastoreShell::cmdLs(const std::vector<std::string>& t_args) {
    const std::string path = t_args.empty() ? cwd_ : normalizePath(t_args[0]);
    RETURN_ERROR_IF(!storage_, "not connected");
    Result<sgrn::datastore::client::DriveListing, std::string> r = storage_->tryListDrive(path, scope_);
    RETURN_IF(r.hasError(), fmt::format("{}: {}", path, r.error()));
    // Align the size column; directories render cyan with a trailing slash.
    size_t name_width = 0;
    for (const sgrn::datastore::client::DriveFolderInfo& d : r.value().folders)
        name_width = std::max(name_width, displayWidth(d.name));
    for (const sgrn::datastore::client::DriveFileInfo& f : r.value().files)
        name_width = std::max(name_width, displayWidth(f.name));
    for (const sgrn::datastore::client::DriveFolderInfo& d : r.value().folders)
        fmt::print(styleDir(), "{}/\n", padCell(d.name, name_width, false));
    for (const sgrn::datastore::client::DriveFileInfo& f : r.value().files) {
        if (f.is_encrypted) {
            fmt::print("{}  {}  [enc]\n", padCell(f.name, name_width, false), humanBytes(f.size));
        } else {
            fmt::print("{}  {}\n", padCell(f.name, name_width, false), humanBytes(f.size));
        }
    }
    return {};
}

Result<void> DatastoreShell::cmdCd(const std::vector<std::string>& t_args) {
    if (t_args.empty()) {
        cwd_ = "/";
        return {};
    }
    const std::string path = normalizePath(t_args[0]);
    if (path == "/") {
        cwd_ = "/";
        return {};
    }
    Result<std::optional<Resolved>> hit = resolve(path);

    RETURN_IF(hit.hasError(), hit.error());

    RETURN_ERROR_IF(!hit.value() || !hit.value()->is_dir, fmt::format("{}: No such directory", path));
    cwd_ = path;
    return {};
}

Result<void> DatastoreShell::cmdCat(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.empty(), "missing file operand");
    const std::string path = normalizePath(t_args[0]);
    RETURN_ERROR_IF(!client_, "not connected");
    sgrn::datastore::client::DatastoreClient::DownloadResult r = client_->doDownload(path, scope_);
    RETURN_ERROR_IF(!r.ok, fmt::format("{}: {}", path, r.message.empty() ? "download failed" : r.message));
    fmt::print("{}", r.bytes);
    return {};
}

Result<void> DatastoreShell::cmdGet(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.empty(), "missing remote path (get <remote> [local])");
    const std::string remote = normalizePath(t_args[0]);
    std::string local = (t_args.size() > 1) ? expandLocalPath(t_args[1]) : baseName(remote);
    if (std::filesystem::is_directory(local)) {
        local = (std::filesystem::path(local) / baseName(remote)).string();
    }
    RETURN_ERROR_IF(!storage_, "not connected");
    const sgrn::datastore::client::TransferOutcome outcome = storage_->download(remote, local, scope_);
    RETURN_ERROR_IF(!outcome.ok, fmt::format("{}: {}", remote, outcome.detail));
    return {};
}

Result<void> DatastoreShell::cmdPut(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.empty(), "missing local path (put <local> [remote] [--encrypt])");
    for (const std::string& a : t_args) {
        if (a == "--encrypt" || a == "-e")
            return cmdRput(t_args);
    }
    const std::string local = expandLocalPath(t_args[0]);
    std::string remote = (t_args.size() > 1) ? normalizePath(t_args[1]) : normalizePath(baseName(local));
    if (remote == "/" || (t_args.size() > 1 && (t_args[1] == "." || t_args[1] == ".." || t_args[1].back() == '/'))) {
        remote = normalizePath(remote + "/" + baseName(local));
    } else {
        Result<std::optional<Resolved>> hit = resolve(remote);
        RETURN_IF(hit.hasError(), hit.error());
        if (hit.value() && hit.value()->is_dir)
            remote = normalizePath(remote + "/" + baseName(local));
    }
    RETURN_ERROR_IF(!storage_, "not connected");
    const sgrn::datastore::client::TransferOutcome outcome = storage_->upload(remote, local, scope_);
    RETURN_ERROR_IF(!outcome.ok, fmt::format("{} -> {}: {}", local, remote, outcome.detail));
    return {};
}

Result<void> DatastoreShell::cmdMkdir(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.empty(), "missing operand");
    const std::string path = normalizePath(t_args[0]);
    RETURN_ERROR_IF(!storage_ || !storage_->createDirectory(path, scope_), fmt::format("cannot create directory '{}'", path));
    return {};
}

Result<void> DatastoreShell::cmdMv(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.size() < 2, "missing operand (mv <src> <dst>)");
    const DatastoreShell::ScopedPath src_sp = resolveScopedPath(t_args[0]);
    const DatastoreShell::ScopedPath dst_sp = resolveScopedPath(t_args[1]);
    const std::string& src = src_sp.path;
    const std::string& dst = dst_sp.path;
    Result<std::optional<DatastoreShell::Resolved>> hit = resolve(src, src_sp.scope);
    RETURN_IF(hit.hasError(), hit.error());
    RETURN_ERROR_IF(!hit.value(), fmt::format("{}: No such file or directory", src));
    const Resolved& src_hit = hit.value().value();
    IF_ERROR_PROPAGATE(requireId(src, src_hit));
    std::string parent;
    std::string new_name;
    Result<std::optional<DatastoreShell::Resolved>> dst_hit = resolve(dst, dst_sp.scope);
    RETURN_IF(dst_hit.hasError(), dst_hit.error());
    if (dst_hit.value().has_value() && dst_hit.value().value().is_dir) {
        parent = dst;
        new_name = baseName(src);
    } else {
        parent = dirName(dst);
        new_name = baseName(dst);
    }
    std::optional<int64_t> parent_id;
    if (parent != "/") {
        Result<std::optional<DatastoreShell::Resolved>> parent_hit = resolve(parent, dst_sp.scope);
        RETURN_IF(parent_hit.hasError(), parent_hit.error());
        RETURN_ERROR_IF(
            !parent_hit.value().has_value() || !parent_hit.value().value().is_dir, fmt::format("{}: No such directory", parent));
        parent_id = parent_hit.value().value().id;
    }
    RETURN_ERROR_IF(!storage_ || !storage_->moveItem(src_hit.id.value(), src_hit.type, new_name, parent_id, dst_sp.scope),
        fmt::format("{} -> {}: failed", src, dst));
    return {};
}

Result<void> DatastoreShell::cmdCp(const std::vector<std::string>& t_args) {
    bool recursive = false;
    std::vector<std::string> pos;
    for (const std::string& a : t_args) {
        if (a == "-r" || a == "-R" || a == "--recursive")
            recursive = true;
        else
            pos.push_back(a);
    }
    RETURN_ERROR_IF(pos.size() < 2, "missing operand (cp [-r] <src>[?version=N] <dst>)");
    RETURN_ERROR_IF(!storage_, "not connected");

    std::string raw_src = pos[0];
    std::optional<int32_t> version;
    const size_t qpos = raw_src.find('?');
    if (qpos != std::string::npos) {
        const std::string query = raw_src.substr(qpos + 1);
        raw_src = raw_src.substr(0, qpos);
        if (query.rfind("version=", 0) == 0) {
            try {
                const int32_t v = std::stoi(query.substr(8));
                RETURN_ERROR_IF(v <= 0, "version must be a positive integer");
                version = v;
            } catch (...) {
                return sgrn::Error(fmt::format("invalid version query '{}'", query));
            }
        } else {
            return sgrn::Error(fmt::format("unsupported query parameter '{}'", query));
        }
    }

    const DatastoreShell::ScopedPath src_sp = resolveScopedPath(raw_src);
    const std::string& src = src_sp.path;
    Result<std::optional<DatastoreShell::Resolved>> hit = resolve(src, src_sp.scope);
    RETURN_IF(hit.hasError(), hit.error());
    RETURN_ERROR_IF(!hit.value(), fmt::format("{}: No such file or directory", src));
    const Resolved& src_hit = hit.value().value();
    IF_ERROR_PROPAGATE(requireId(src, src_hit));
    RETURN_ERROR_IF(src_hit.is_dir && !recursive, fmt::format("cp: -r not specified; omitting directory '{}'", src));
    RETURN_ERROR_IF(src_hit.is_dir && version.has_value(), "version query is not supported when copying a directory");

    const DatastoreShell::ScopedPath dst_sp = resolveScopedPath(pos[1]);
    const std::string& dst = dst_sp.path;
    std::string parent;
    std::string new_name;
    Result<std::optional<DatastoreShell::Resolved>> dst_hit = resolve(dst, dst_sp.scope);
    RETURN_IF(dst_hit.hasError(), dst_hit.error());
    if (dst_hit.value().has_value() && dst_hit.value().value().is_dir) {
        parent = dst;
        new_name = baseName(src);
    } else {
        parent = dirName(dst);
        new_name = baseName(dst);
    }

    std::optional<int64_t> parent_id;
    std::string target_domain;
    if (parent != "/") {
        Result<std::optional<DatastoreShell::Resolved>> parent_hit = resolve(parent, dst_sp.scope);
        RETURN_IF(parent_hit.hasError(), parent_hit.error());
        RETURN_ERROR_IF(
            !parent_hit.value().has_value() || !parent_hit.value().value().is_dir, fmt::format("{}: No such directory", parent));
        parent_id = parent_hit.value().value().id;
    }
    if (!parent_id.has_value() && parent.rfind("/domains/", 0) == 0) {
        const std::string rest = parent.substr(9);
        const size_t slash = rest.find('/');
        target_domain = (slash == std::string::npos) ? rest : rest.substr(0, slash);
    }

    Result<bool, std::string> res =
        storage_->copyItem(src_hit.id.value(), new_name, parent_id, target_domain, version, src_hit.type, recursive);
    RETURN_IF(res.hasError(), fmt::format("{} -> {}: {}", src, dst, res.error()));
    return {};
}

Result<void> DatastoreShell::cmdRm(const std::vector<std::string>& t_args) {
    bool recursive = false;
    std::vector<std::string> paths;
    for (const std::string& a : t_args) {
        if (a == "-r" || a == "-R" || a == "--recursive")
            recursive = true;
        else
            paths.push_back(a);
    }
    RETURN_ERROR_IF(paths.empty(), "missing operand (rm [-r] <path>)");
    std::vector<std::string> errors;
    for (const std::string& p : paths) {
        const std::string path = normalizePath(p);
        if (path == "/") {
            errors.push_back("refusing to remove root");
            continue;
        }
        Result<std::optional<Resolved>> hit = resolve(path);
        if (hit.hasError()) {
            errors.push_back(hit.error());
            continue;
        }
        if (!hit.value()) {
            errors.push_back(fmt::format("{}: No such file or directory", path));
            continue;
        }
        const Resolved& entry = *hit.value();
        if (entry.is_dir && !recursive) {
            errors.push_back(fmt::format("{}: is a directory (use -r)", path));
            continue;
        }
        Result<void> id_check = requireId(path, entry);
        if (id_check.hasError()) {
            errors.push_back(id_check.error());
            continue;
        }
        if (!storage_ || !storage_->deleteItem(*entry.id, entry.type, scope_))
            errors.push_back(fmt::format("{}: failed", path));
    }
    if (!errors.empty()) {
        std::string joined;
        for (size_t i = 0; i < errors.size(); ++i) {
            if (i > 0)
                joined += "\n";
            joined += errors[i];
        }
        return ::sgrn::Error(std::move(joined));
    }
    return {};
}

Result<void> DatastoreShell::cmdTree(const std::vector<std::string>& t_args) {
    const std::string path = t_args.empty() ? cwd_ : normalizePath(t_args[0]);
    fmt::print("{}\n", path);
    return treeRecursive(path, "");
}

Result<void> DatastoreShell::cmdDu(const std::vector<std::string>& t_args) {
    const std::string path = t_args.empty() ? cwd_ : normalizePath(t_args[0]);
    Result<uint64_t> total = duRecursive(path);
    RETURN_IF(total.hasError(), total.error());
    fmt::print("{} {}\n", humanBytes(static_cast<int64_t>(total.value())), path);
    return {};
}

Result<void> DatastoreShell::cmdZip(const std::vector<std::string>& t_args) {
    RETURN_ERROR_IF(t_args.empty(), "missing remote path (zip <remote-dir> [local.zip])");
    const std::string remote = normalizePath(t_args[0]);
    const std::string local = (t_args.size() > 1) ? expandLocalPath(t_args[1]) : baseName(remote) + ".zip";
    RETURN_ERROR_IF(!storage_, "not connected");
    const sgrn::datastore::client::TransferOutcome outcome = storage_->downloadZip(remote, local, scope_);
    RETURN_ERROR_IF(!outcome.ok, fmt::format("{}: {}", remote, outcome.detail));
    return {};
}

} // namespace sgrn::datastore::shell
