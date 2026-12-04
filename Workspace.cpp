#include "Workspace.h"
#include <algorithm>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

Workspace::Workspace()
    : root("/", nullptr), current(&root) {
}

std::string Workspace::pwd() const {
    if (current == &root) {
        return "/";
    }

    std::string path;
    const Directory* directory = current;

    while (directory != &root) {
        path = "/" + directory->name + path;
        directory = directory->parent;
    }

    return path;
}

std::string Workspace::ls() const {
    std::vector<std::string> names;

    for (const Directory* directory : current->directories) {
        names.push_back(directory->name);
    }

    for (const File& file : current->files) {
        names.push_back(file.name);
    }

    for (std::size_t i = 1; i < names.size(); ++i) {
        std::string name = names[i];
        std::size_t j = i;

        while (j > 0 && name < names[j - 1]) {
            names[j] = names[j - 1];
            --j;
        }

        names[j] = name;
    }

    std::string result;
    for (const std::string& name : names) {
        result += name + "\n";
    }

    return result;
}

void Workspace::mkdir(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.find('/') != std::string::npos) {
        throw std::string("Invalid directory name");
    }

    for (const Directory* directory : current->directories) {
        if (directory->name == name) {
            throw std::string("Name already exists: ") + name;
        }
    }

    for (const File& file : current->files) {
        if (file.name == name) {
            throw std::string("Name already exists: ") + name;
        }
    }

    Directory* directory = new Directory(name, current);
    try {
        current->directories.push_back(directory);
    }
    catch (...) {
        delete directory;
        throw;
    }
}

void Workspace::touch(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.find('/') != std::string::npos) {
        throw std::string("Invalid file name");
    }

    for (const Directory* directory : current->directories) {
        if (directory->name == name) {
            throw std::string("Name already exists: ") + name;
        }
    }

    for (const File& file : current->files) {
        if (file.name == name) {
            return;
        }
    }

    current->files.push_back(File{name, {}});
}

void Workspace::cd(const std::string& path) {
    if (path.empty()) {
        throw std::string("Usage: cd <directory-path>");
    }

    Directory* target = current;

    // If the path starts with /, start from the root.
    if (path.front() == '/') {
        while (target->parent != nullptr) {
            target = target->parent;
        }
    }

    std::istringstream input(path);
    std::string part;

    while (std::getline(input, part, '/')) {
        if (part.empty() || part == ".") {
            continue;
        }

        if (part == "..") {
            if (target->parent != nullptr) {
                target = target->parent;
            }
            continue;
        }

        Directory* next = nullptr;
        for (Directory* directory : target->directories) {
            if (directory->name == part) {
                next = directory;
                break;
            }
        }

        if (next == nullptr) {
            throw std::string("Directory not found: ") + path;
        }

        target = next;
    }

    current = target;
}

void Workspace::echo(const std::string& text,
                     const std::string& name,
                     bool append) {
    touch(name);

    for (File& file : current->files) {
        if (file.name == name) {
            if (!append) {
                file.lines.clear();
            }

            file.lines.push_back(text);
            return;
        }
    }
}

std::string Workspace::cat(const std::string& name) const {
    for (const File& file : current->files) {
        if (file.name == name) {
            std::string result;
            for (const std::string& line : file.lines) {
                result += line + "\n";
            }
            return result;
        }
    }

    throw std::string("File not found: ") + name;
}

void Workspace::rm(const std::string& name) {
    for (auto it = current->files.begin(); it != current->files.end(); ++it) {
        if (it->name == name) {
            current->files.erase(it);
            return;
        }
    }

    for (const Directory* directory : current->directories) {
        if (directory->name == name) {
            throw std::string("Cannot remove a directory: ") + name;
        }
    }

    throw std::string("File not found: ") + name;
}

bool Workspace::hasRepository() const {
    for (const Directory* directory = current;
         directory != nullptr;
         directory = directory->parent) {
        for (const Repository& repository : repositories) {
            if (repository.root == directory) {
                return true;
            }
        }
    }

    return false;
}

void Workspace::initRepository() {
    if (hasRepository()) {
        throw std::string("Already inside a git repository");
    }

    repositories.push_back(Repository{current, "main", {}, {}, {{"main", 0}}});
}

std::string Workspace::relativeDirectoryPath(
    const Directory* directory,
    const Directory* repositoryRoot) const {

    std::string path;

    while (directory != repositoryRoot) {
        path = directory->name + "/" + path;
        directory = directory->parent;
    }

    return path;
}

void Workspace::collectFiles(
    const Directory* directory,
    const std::string& prefix,
    std::vector<StagedFile>& files) const {

    for (const File& file : directory->files) {
        files.push_back(StagedFile{prefix + file.name, file.lines});
    }

    for (const Directory* child : directory->directories) {
        collectFiles(child, prefix + child->name + "/", files);
    }
}

void Workspace::add(const std::string& name) {
    // Find the closest repository root, starting at the current directory.
    Repository* repository = nullptr;

    for (Directory* directory = current;
         directory != nullptr && repository == nullptr;
         directory = directory->parent) {

        for (Repository& candidate : repositories) {
            if (candidate.root == directory) {
                repository = &candidate;
                break;
            }
        }
    }

    if (repository == nullptr) {
        throw std::string("Not a git repository");
    }

    const std::string prefix = relativeDirectoryPath(current, repository->root);
    auto& staging = repository->staging;
    auto& unresolved = repository->unresolvedPaths;
    auto resolve = [&](const std::string& path) {
        for (auto it = unresolved.begin(); it != unresolved.end(); ++it) {
            if (*it == path) {
                unresolved.erase(it);
                return true;
            }
        }
        return false;
    };

    if (name == ".") {
        // Remove old entries only for the current directory and its children.
        for (auto it = staging.begin(); it != staging.end();) {
            if (it->path.rfind(prefix, 0) == 0) {
                it = staging.erase(it);
            } else {
                ++it;
            }
        }

        // Copy the files that still exist in this part of the workspace.
        collectFiles(current, prefix, staging);
        for (auto it = unresolved.begin(); it != unresolved.end();) {
            if (it->rfind(prefix, 0) == 0) {
                it = unresolved.erase(it);
            } else {
                ++it;
            }
        }
        return;
    }

    if (name == ".." || name.find_first_of("/\\") != std::string::npos) {
        throw std::string("Usage: git add <file-name>|.");
    }

    const std::string path = prefix + name;

    // If the file exists, update its staged copy or add a new one.
    for (const File& file : current->files) {
        if (file.name == name) {
            for (StagedFile& stagedFile : staging) {
                if (stagedFile.path == path) {
                    stagedFile.lines = file.lines;
                    resolve(path);
                    return;
                }
            }

            staging.push_back(StagedFile{path, file.lines});
            resolve(path);
            return;
        }
    }

    // If the workspace file was deleted, remove its staged entry.
    for (auto it = staging.begin(); it != staging.end(); ++it) {
        if (it->path == path) {
            staging.erase(it);
            resolve(path);
            return;
        }
    }

    if (resolve(path)) {
        return;
    }
    throw std::string("File not found: " + name);
}

Workspace::Repository& Workspace::currentRepository() {
    for (Directory* directory = current;
         directory != nullptr;
         directory = directory->parent) {
        for (Repository& repository : repositories) {
            if (repository.root == directory) {
                return repository;
            }
        }
    }

    throw std::string("Not a git repository");
}

bool Workspace::sameSnapshot(const std::vector<StagedFile>& left,
                             const std::vector<StagedFile>& right) {
    if (left.size() != right.size()) {
        return false;
    }

    // Compare by path, not by position in the vector.
    for (const StagedFile& file : left) {
        bool found = false;

        for (const StagedFile& other : right) {
            if (file.path == other.path && file.lines == other.lines) {
                found = true;
                break;
            }
        }

        if (!found) {
            return false;
        }
    }

    return true;
}

Workspace::Branch& Workspace::activeBranch(Repository& repository) {
    for (Branch& branch : repository.branches) {
        if (branch.name == repository.branchName) {
            return branch;
        }
    }

    throw std::string("Active branch not found");
}

const Workspace::Commit* Workspace::findCommit(
    const Repository& repository, int id) {
    for (const Commit& commit : repository.commits) {
        if (commit.id == id) {
            return &commit;
        }
    }

    return nullptr;
}

bool Workspace::isAncestor(const Repository& repository,
                            int ancestorId, int descendantId) {
    if (ancestorId == 0 || descendantId == 0) {
        return false;
    }

    std::vector<int> pending{descendantId};
    std::vector<int> visited;

    while (!pending.empty()) {
        const int id = pending.back();
        pending.pop_back();

        bool alreadyVisited = false;
        for (int seenId : visited) {
            if (seenId == id) {
                alreadyVisited = true;
                break;
            }
        }
        if (alreadyVisited) {
            continue;
        }
        visited.push_back(id);

        const Commit* commit = findCommit(repository, id);
        if (commit == nullptr) {
            continue;
        }
        if (id == ancestorId) {
            return true;
        }

        if (commit->parentId != 0) {
            pending.push_back(commit->parentId);
        }
        if (commit->secondParentId != 0) {
            pending.push_back(commit->secondParentId);
        }
    }

    return false;
}

int Workspace::findMergeBase(const Repository& repository,
                             int leftId, int rightId) {
    // Commit IDs increase as new commits are created.
    // Visit newer commits first to skip older common ancestors.
    for (auto it = repository.commits.rbegin();
         it != repository.commits.rend(); ++it) {
        if (isAncestor(repository, it->id, leftId) &&
            isAncestor(repository, it->id, rightId)) {
            return it->id;
        }
    }

    return 0; // No common ancestor.
}

int Workspace::headCommitId(Repository& repository) {
    if (repository.detachedCommitId != 0) {
        return repository.detachedCommitId;
    }

    return activeBranch(repository).tipCommitId;
}

void Workspace::ensureCheckoutClean(Repository& repository) {
    const Commit* head = findCommit(repository, headCommitId(repository));
    const std::vector<StagedFile> emptySnapshot;
    const auto& committed = head != nullptr ? head->snapshot : emptySnapshot;

    // Staged changes: compare the staging area with HEAD.
    if (!sameSnapshot(repository.staging, committed)) {
        throw std::string("Commit or discard your changes before checkout");
    }

    std::vector<StagedFile> working;
    collectFiles(repository.root, "", working);

    // Unstaged changes: check only tracked files.
    for (const StagedFile& staged : repository.staging) {
        const auto it = std::find_if(
            working.begin(), working.end(),
            [&staged](const StagedFile& file) {
                return file.path == staged.path;
            });

        if (it == working.end() || it->lines != staged.lines) {
            throw std::string("Commit or discard your changes before checkout");
        }
    }
}

void Workspace::commit(const std::string& message,
                       const std::string& authorName,
                       const std::string& authorEmail) {
    Repository& repository = currentRepository();

    if (repository.detachedCommitId != 0) {
        throw std::string("Cannot commit in detached HEAD state");
    }

    if (authorName.empty() || authorEmail.empty()) {
        throw std::string("Set user.name and user.email before committing");
    }

    Branch& branch = activeBranch(repository);
    const Commit* head = findCommit(repository, branch.tipCommitId);
    const std::vector<StagedFile> emptySnapshot;
    const auto& previous = head != nullptr ? head->snapshot : emptySnapshot;

    if (!repository.unresolvedPaths.empty()) {
        throw std::string("Cannot commit: unresolved merge conflicts");
    }

    if (repository.mergeParentId == 0 && sameSnapshot(repository.staging, previous)) {
        std::vector<StagedFile> workingFiles;
        collectFiles(repository.root, "", workingFiles);

        if (sameSnapshot(workingFiles, repository.staging)) {
            std::cout << "nothing to commit, working tree clean\n";
        } else {
            std::cout << "no changes added to commit\n";
        }

        return;
    }

    const int parentId = branch.tipCommitId;
    const std::time_t now = std::time(nullptr);
    const std::tm* localTime = std::localtime(&now);

    if (localTime == nullptr) {
        throw std::string("Could not read the commit time");
    }

    std::ostringstream date;
    date << std::put_time(localTime, "%Y-%m-%d %H:%M:%S");

    const int id = nextCommitId;
    repository.commits.push_back(Commit{
        id, parentId, message, authorName, authorEmail,
        date.str(), repository.staging, repository.mergeParentId
    });
    branch.tipCommitId = id;
    repository.mergeParentId = 0;
    ++nextCommitId;

    std::cout << '[' << repository.branchName << ' ' << id
              << "] " << message << '\n';
}

void Workspace::reset(const std::string& name) {
    if (name == "." || name == ".." ||
        name.find_first_of("/\\") != std::string::npos) {
        throw std::string("Usage: git reset <file-name>");
    }

    Repository& repository = currentRepository();
    const std::string path = relativeDirectoryPath(current, repository.root) + name;

    const Commit* head = findCommit(repository, headCommitId(repository));
    const StagedFile* committedFile = nullptr;
    if (head != nullptr) {
        for (const StagedFile& file : head->snapshot) {
            if (file.path == path) {
                committedFile = &file;
                break;
            }
        }
    }

    auto& staging = repository.staging;
    for (auto it = staging.begin(); it != staging.end(); ++it) {
        if (it->path == path) {
            if (committedFile != nullptr) {
                it->lines = committedFile->lines;
            } else {
                staging.erase(it);
            }
            return;
        }
    }

    if (committedFile != nullptr) {
        staging.push_back(*committedFile);
    }
}

void Workspace::diff(const std::string& name) {
    if (name.empty() || name == "." || name == ".." ||
        name.find_first_of("/\\") != std::string::npos) {
        throw std::string("Usage: git diff <file-name>");
    }

    const Repository& repository = currentRepository();
    const std::string path =
        relativeDirectoryPath(current, repository.root) + name;

    const File* workingFile = nullptr;
    for (const File& file : current->files) {
        if (file.name == name) {
            workingFile = &file;
            break;
        }
    }

    if (workingFile == nullptr) {
        throw std::string("File not found: ") + name;
    }

    const StagedFile* stagedFile = nullptr;
    for (const StagedFile& file : repository.staging) {
        if (file.path == path) {
            stagedFile = &file;
            break;
        }
    }

    if (stagedFile == nullptr) {
        throw std::string("File not in staging: ") + name;
    }

    const auto& oldLines = stagedFile->lines;
    const auto& newLines = workingFile->lines;

    for (std::size_t i = 0; i < oldLines.size() || i < newLines.size(); ++i) {
        const bool hasOld = i < oldLines.size();
        const bool hasNew = i < newLines.size();

        if (hasOld && hasNew && oldLines[i] == newLines[i]) {
            continue;
        }

        if (hasOld) {
            std::cout << "- " << (i + 1) << ": " << oldLines[i] << '\n';
        }
        if (hasNew) {
            std::cout << "+ " << (i + 1) << ": " << newLines[i] << '\n';
        }
    }
}

void Workspace::status() {
    Repository& repository = currentRepository();
    const Commit* head = findCommit(repository, headCommitId(repository));
    const std::vector<StagedFile> emptySnapshot;
    const auto& committed = head != nullptr ? head->snapshot : emptySnapshot;
    const auto& staging = repository.staging;

    std::vector<StagedFile> working;
    collectFiles(repository.root, "", working);

    struct StatusEntry {
        std::string path;
        std::string label;
    };

    std::vector<StatusEntry> stagedChanges;
    std::vector<StatusEntry> unstagedChanges;
    std::vector<StatusEntry> untrackedFiles;

    auto findFile = [](const std::vector<StagedFile>& files,
                       const std::string& path) -> const StagedFile* {
        for (const StagedFile& file : files) {
            if (file.path == path) {
                return &file;
            }
        }
        return nullptr;
    };

    for (const StagedFile& file : staging) {
        const StagedFile* oldFile = findFile(committed, file.path);
        if (oldFile == nullptr) {
            stagedChanges.push_back({file.path, "new file: "});
        } else if (oldFile->lines != file.lines) {
            stagedChanges.push_back({file.path, "modified: "});
        }

        const StagedFile* workingFile = findFile(working, file.path);
        if (workingFile == nullptr) {
            unstagedChanges.push_back({file.path, "deleted: "});
        } else if (workingFile->lines != file.lines) {
            unstagedChanges.push_back({file.path, "modified: "});
        }
    }

    for (const StagedFile& file : committed) {
        if (findFile(staging, file.path) == nullptr) {
            stagedChanges.push_back({file.path, "deleted: "});
        }
    }

    for (const StagedFile& file : working) {
        if (findFile(staging, file.path) == nullptr) {
            untrackedFiles.push_back({file.path, ""});
        }
    }

    auto printSection = [](const char* title, std::vector<StatusEntry>& entries) {
        if (entries.empty()) {
            return;
        }

        std::sort(entries.begin(), entries.end(),
                  [](const StatusEntry& a, const StatusEntry& b) {
                      return a.path < b.path;
                  });

        std::cout << '\n' << title << ":\n";
        for (const StatusEntry& entry : entries) {
            std::cout << "    " << entry.label << entry.path << '\n';
        }
    };

    if (repository.detachedCommitId != 0) {
        std::cout << "HEAD detached at " << repository.detachedCommitId << '\n';
    } else {
        std::cout << "On branch " << repository.branchName << '\n';
    }

    if (stagedChanges.empty() && unstagedChanges.empty() &&
        untrackedFiles.empty()) {
        std::cout << "nothing to commit, working tree clean\n";
        return;
    }

    printSection("Staged changes", stagedChanges);
    printSection("Modified (not staged)", unstagedChanges);
    printSection("Untracked files", untrackedFiles);
}

void Workspace::log() {
    Repository& repository = currentRepository();
    const Commit* entry = findCommit(repository, headCommitId(repository));

    if (entry == nullptr) {
        throw std::string("No commits yet");
    }

    while (entry != nullptr) {
        std::cout << "commit " << entry->id << '\n'
                  << "Author: " << entry->authorName
                  << " <" << entry->authorEmail << ">\n"
                  << "Date: " << entry->date << "\n\n"
                  << "    " << entry->message << '\n';

        entry = findCommit(repository, entry->parentId);
        if (entry != nullptr) {
            std::cout << '\n';
        }
    }
}

void Workspace::listBranches() {
    const Repository& repository = currentRepository();
    std::vector<std::string> names;

    for (const Branch& branch : repository.branches) {
        names.push_back(branch.name);
    }

    std::sort(names.begin(), names.end());

    for (const std::string& name : names) {
        std::cout << (repository.detachedCommitId == 0 &&
                      name == repository.branchName ? "* " : "  ")
                  << name << '\n';
    }
}

void Workspace::createBranch(const std::string& name) {
    Repository& repository = currentRepository();

    const std::string allowed =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";

    if (name.empty() ||
        name.find_first_not_of(allowed) != std::string::npos ||
        name.find_first_not_of("0123456789") == std::string::npos) {
        throw std::string("Invalid branch name: ") + name;
    }

    const int tipCommitId = headCommitId(repository);
    if (tipCommitId == 0) {
        throw std::string("No commits yet");
    }

    for (const Branch& branch : repository.branches) {
        if (branch.name == name) {
            throw std::string("Branch already exists: ") + name;
        }
    }

    repository.branches.push_back(Branch{name, tipCommitId});
}

void Workspace::deleteBranch(const std::string& name) {
    Repository& repository = currentRepository();

    if (repository.detachedCommitId == 0 && name == repository.branchName) {
        throw std::string("Cannot delete the active branch: ") + name;
    }

    auto& branches = repository.branches;
    for (auto it = branches.begin(); it != branches.end(); ++it) {
        if (it->name == name) {
            branches.erase(it);
            return;
        }
    }

    throw std::string("Branch not found: ") + name;
}

void Workspace::restoreSnapshot(
    Repository& repository,
    const std::vector<StagedFile>& destination) {
    auto hasPath = [](const std::vector<StagedFile>& files,
                      const std::string& path) {
        for (const StagedFile& file : files) {
            if (file.path == path) {
                return true;
            }
        }
        return false;
    };

    std::vector<StagedFile> working;
    collectFiles(repository.root, "", working);

    // Keep untracked files, but reject any path collision.
    for (const StagedFile& file : working) {
        if (hasPath(repository.staging, file.path)) {
            continue;
        }

        for (const StagedFile& next : destination) {
            if (file.path == next.path ||
                next.path.rfind(file.path + "/", 0) == 0 ||
                file.path.rfind(next.path + "/", 0) == 0) {
                throw std::string("Untracked file would be overwritten: ") +
                      file.path;
            }
        }
    }

    // Find the containing directory without changing the shell's current path.
    auto parentFor = [&repository](const std::string& path, bool create) {
        Directory* parent = repository.root;
        std::size_t start = 0;
        std::size_t slash;

        while ((slash = path.find('/', start)) != std::string::npos) {
            const std::string part = path.substr(start, slash - start);
            Directory* child = nullptr;

            for (Directory* directory : parent->directories) {
                if (directory->name == part) {
                    child = directory;
                    break;
                }
            }

            if (child == nullptr) {
                if (!create) {
                    return static_cast<Directory*>(nullptr);
                }

                child = new Directory(part, parent);
                try {
                    parent->directories.push_back(child);
                } catch (...) {
                    delete child;
                    throw;
                }
            }

            parent = child;
            start = slash + 1;
        }

        return parent;
    };

    auto fileName = [](const std::string& path) {
        const auto slash = path.rfind('/');
        return slash == std::string::npos ? path : path.substr(slash + 1);
    };

    // Do not replace an existing directory with a file.
    for (const StagedFile& file : destination) {
        Directory* parent = parentFor(file.path, false);
        if (parent != nullptr) {
            for (const Directory* child : parent->directories) {
                if (child->name == fileName(file.path)) {
                    throw std::string("Directory blocks checkout: ") + file.path;
                }
            }
        }
    }

    // Remove tracked files that do not exist in the destination.
    for (const StagedFile& file : repository.staging) {
        if (hasPath(destination, file.path)) {
            continue;
        }

        Directory* parent = parentFor(file.path, false);
        if (parent != nullptr) {
            const std::string base = fileName(file.path);
            auto& files = parent->files;
            files.erase(std::remove_if(files.begin(), files.end(),
                [&base](const File& entry) { return entry.name == base; }),
                files.end());
        }
    }

    // Restore destination contents, leaving unrelated files untouched.
    for (const StagedFile& file : destination) {
        Directory* parent = parentFor(file.path, true);
        const std::string base = fileName(file.path);
        auto& files = parent->files;
        const auto it = std::find_if(files.begin(), files.end(),
            [&base](const File& entry) { return entry.name == base; });

        if (it == files.end()) {
            files.push_back(File{base, file.lines});
        } else {
            it->lines = file.lines;
        }
    }

    repository.staging = destination;
}

void Workspace::checkout(const std::string& name) {
    Repository& repository = currentRepository();
    if (repository.mergeParentId != 0) {
        throw std::string("Finish the current merge before checkout");
    }

    bool byId = !name.empty();
    for (char ch : name) {
        if (ch < '0' || ch > '9') {
            byId = false;
            break;
        }
    }

    const Commit* target = nullptr;

    if (byId) {
        for (const Commit& commit : repository.commits) {
            if (std::to_string(commit.id) == name) {
                target = &commit;
                break;
            }
        }

        if (target == nullptr) {
            throw std::string("Commit not found: ") + name;
        }
    } else {
        const Branch* targetBranch = nullptr;
        for (const Branch& branch : repository.branches) {
            if (branch.name == name) {
                targetBranch = &branch;
                break;
            }
        }

        if (targetBranch == nullptr) {
            throw std::string("Branch not found: ") + name;
        }

        if (repository.detachedCommitId == 0 && name == repository.branchName) {
            std::cout << "Already on '" << name << "'\n";
            return;
        }

        target = findCommit(repository, targetBranch->tipCommitId);
    }

    ensureCheckoutClean(repository);

    const std::vector<StagedFile> emptySnapshot;
    const auto& destination = target != nullptr ? target->snapshot : emptySnapshot;

    restoreSnapshot(repository, destination);

    if (byId) {
        repository.detachedCommitId = target->id;
        std::cout << "HEAD detached at " << target->id << '\n';
    } else {
        repository.branchName = name;
        repository.detachedCommitId = 0;
        std::cout << "Switched to branch '" << name << "'\n";
    }
}

void Workspace::merge(const std::string& name,
                      const std::string& authorName,
                      const std::string& authorEmail) {
    Repository& repository = currentRepository();
    if (repository.mergeParentId != 0) {
        throw std::string("Finish the current merge before merging again");
    }

    if (repository.detachedCommitId != 0) {
        throw std::string("Cannot merge in detached HEAD state");
    }

    const Branch* targetBranch = nullptr;
    for (const Branch& branch : repository.branches) {
        if (branch.name == name) {
            targetBranch = &branch;
            break;
        }
    }

    if (targetBranch == nullptr) {
        throw std::string("Branch not found: ") + name;
    }

    Branch& currentBranch = activeBranch(repository);
    const int currentId = currentBranch.tipCommitId;
    const int targetId = targetBranch->tipCommitId;

    // Check both staging and the working tree before changing anything.
    const Commit* head = findCommit(repository, currentId);
    const std::vector<StagedFile> emptySnapshot;
    const auto& committed = head != nullptr ? head->snapshot : emptySnapshot;

    std::vector<StagedFile> working;
    collectFiles(repository.root, "", working);

    if (!sameSnapshot(repository.staging, committed) ||
        !sameSnapshot(working, repository.staging)) {
        throw std::string("Commit or discard your changes before merge");
    }

    if (targetId == 0 || currentId == targetId ||
        isAncestor(repository, targetId, currentId)) {
        std::cout << "Already up to date\n";
        return;
    }

    if (currentId == 0 || isAncestor(repository, currentId, targetId)) {
        const Commit* target = findCommit(repository, targetId);
        if (target == nullptr) {
            throw std::string("Commit not found");
        }

        restoreSnapshot(repository, target->snapshot);
        currentBranch.tipCommitId = targetId;
        std::cout << "Fast-forward\n";
        return;
    }

    const Commit* base = findCommit(
        repository, findMergeBase(repository, currentId, targetId));
    const Commit* target = findCommit(repository, targetId);

    if (target == nullptr) {
        throw std::string("Cannot find the target snapshot for three-way merge");
    }

    const auto& baseFiles = base != nullptr ? base->snapshot : emptySnapshot;
    const auto& ourFiles = committed;
    const auto& theirFiles = target->snapshot;

    std::vector<std::string> paths;
    for (const auto* snapshot : {&baseFiles, &ourFiles, &theirFiles}) {
        for (const StagedFile& file : *snapshot) {
            bool seen = false;
            for (const std::string& path : paths) {
                if (path == file.path) {
                    seen = true;
                    break;
                }
            }
            if (!seen) {
                paths.push_back(file.path);
            }
        }
    }

    auto fileAt = [](const std::vector<StagedFile>& snapshot,
                     const std::string& path) -> const StagedFile* {
        for (const StagedFile& file : snapshot) {
            if (file.path == path) {
                return &file;
            }
        }
        return nullptr;
    };

    auto sameFile = [](const StagedFile* a, const StagedFile* b) {
        if (a == nullptr || b == nullptr) {
            return a == b;
        }
        return a->lines == b->lines;
    };

    std::vector<StagedFile> merged;
    std::vector<std::string> conflicts;
    std::vector<std::string> conflictMessages;
    for (const std::string& path : paths) {
        const StagedFile* original = fileAt(baseFiles, path);
        const StagedFile* ours = fileAt(ourFiles, path);
        const StagedFile* theirs = fileAt(theirFiles, path);

        const StagedFile* chosen = nullptr;
        if (sameFile(ours, theirs) || sameFile(theirs, original)) {
            chosen = ours;
        } else if (sameFile(ours, original)) {
            chosen = theirs;
        } else {
            if (ours == nullptr || theirs == nullptr) {
                merged.push_back(ours != nullptr ? *ours : *theirs);
                conflicts.push_back(path);
                conflictMessages.push_back("CONFLICT (modify/delete): " + path);
                continue;
            }

            StagedFile combined{path, {}};
            bool conflict = false;
            auto lineAt = [](const StagedFile* file, std::size_t i) {
                return file != nullptr && i < file->lines.size()
                    ? &file->lines[i] : nullptr;
            };
            auto sameLine = [](const std::string* a, const std::string* b) {
                return a == b || (a != nullptr && b != nullptr && *a == *b);
            };

            for (std::size_t i = 0; lineAt(original, i) != nullptr ||
                 lineAt(ours, i) != nullptr || lineAt(theirs, i) != nullptr; ++i) {
                const auto* before = lineAt(original, i);
                const auto* left = lineAt(ours, i);
                const auto* right = lineAt(theirs, i);
                const std::string* line = nullptr;
                if (sameLine(left, right) || sameLine(right, before)) {
                    line = left;
                } else if (sameLine(left, before)) {
                    line = right;
                } else {
                    conflict = true;
                    combined.lines.push_back("<<<<<<< HEAD");
                    if (left != nullptr) combined.lines.push_back(*left);
                    combined.lines.push_back("=======");
                    if (right != nullptr) combined.lines.push_back(*right);
                    combined.lines.push_back(">>>>>>> " + name);
                }
                if (line != nullptr) combined.lines.push_back(*line);
            }

            // Different files added on both branches are a conflict even if
            // their shared prefix is identical and only one has extra lines.
            if (!conflict && original == nullptr) {
                conflict = true;
                combined.lines.clear();
                combined.lines.push_back("<<<<<<< HEAD");
                for (const auto& line : ours->lines) combined.lines.push_back(line);
                combined.lines.push_back("=======");
                for (const auto& line : theirs->lines) combined.lines.push_back(line);
                combined.lines.push_back(">>>>>>> " + name);
            }
            if (conflict) {
                conflicts.push_back(path);
                conflictMessages.push_back("CONFLICT (content): Merge conflict in " + path);
            }
            merged.push_back(combined);
            continue;
        }

        if (chosen != nullptr) {
            merged.push_back(*chosen);
        }
    }

    if (!conflicts.empty()) {
        restoreSnapshot(repository, merged);
        repository.mergeParentId = targetId;
        repository.unresolvedPaths = conflicts;
        for (const auto& path : conflicts) {
            auto& staging = repository.staging;
            for (auto it = staging.begin(); it != staging.end(); ++it) {
                if (it->path == path) {
                    staging.erase(it);
                    break;
                }
            }
        }
        for (const auto& message : conflictMessages) {
            std::cout << message << '\n';
        }
        std::cout << "Automatic merge failed; fix conflicts and then commit the result.\n";
        return;
    }

    if (authorName.empty() || authorEmail.empty()) {
        throw std::string("Set user.name and user.email before committing");
    }

    const std::time_t now = std::time(nullptr);
    const std::tm* localTime = std::localtime(&now);
    if (localTime == nullptr) {
        throw std::string("Could not read the commit time");
    }

    std::ostringstream date;
    date << std::put_time(localTime, "%Y-%m-%d %H:%M:%S");

    const std::string message =
        "Merge branch '" + name + "' into " + currentBranch.name;

    const int id = nextCommitId;
    Commit mergeCommit{
        id, currentId, message, authorName, authorEmail,
        date.str(), merged
    };
    mergeCommit.secondParentId = targetId;

    restoreSnapshot(repository, merged);
    repository.commits.push_back(mergeCommit);
    currentBranch.tipCommitId = id;
    ++nextCommitId;

    std::cout << '[' << currentBranch.name << ' ' << id
              << "] " << message << '\n';
}
