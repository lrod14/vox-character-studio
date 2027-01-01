#pragma once
#include "library.hpp"
#include <windows.h>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace wol::studio {
class LibraryLoader {
public:
    struct Result {
        LibraryPage page;
        std::optional<StudioProject> piece;
        std::string notice;
        bool picking=false;
    };

    // Only the UI submits and consumes. Page changes reuse an in-flight scan.
    void refresh(std::filesystem::path folder) {
        cancel();
        directory=std::move(folder);
    }
    void browse(const EquipmentLibrary& lib) {
        submit({directory,{},lib.query,lib.filter,lib.page,scan.get_token()});
    }
    void pick(std::filesystem::path file) {
        submit({{},std::move(file)});
    }
    void cancel() {
        scan.request_stop();
        scan=std::stop_source{};
        cancelRequest();
    }
    void cancelRequest() {
        std::lock_guard lock(mutex);
        current.request_stop();
        pending.reset();
        ready.reset();
        // Only for abandoned scans or picks. Page changes still share the scan.
        // Best effort for blocked Windows reads. The worker always joins normally.
        CancelSynchronousIo(worker.native_handle());
    }
    std::optional<Result> poll() {
        std::lock_guard lock(mutex);
        return std::exchange(ready,{});
    }
    ~LibraryLoader() {
        scan.request_stop();
        cancelRequest();
    }

private:
    struct Request {
        std::filesystem::path folder,file;
        std::string query;
        int filter=-1,page=0;
        std::stop_token scan,job;
    };
    std::filesystem::path directory;
    std::stop_source scan,current;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::optional<Request> pending;
    std::optional<Result> ready;
    // Declared last so shutdown joins before destroying the mailbox.
    std::jthread worker{[this](std::stop_token stop){ run(stop); }};

    void submit(Request request) {
        std::lock_guard lock(mutex);
        current.request_stop();
        current=std::stop_source{};
        request.job=current.get_token();
        ready.reset();
        pending=std::move(request);
        wake.notify_one();
    }
    void run(std::stop_token stop) {
        StudioCore core;
        LibraryIndex index;
        std::stop_token indexed;
        std::string folderNotice;
        while (!stop.stop_requested()) {
            std::unique_lock lock(mutex);
            if (!wake.wait(lock,stop,[&]{ return pending.has_value(); })) break;
            auto request=std::move(*pending);
            pending.reset();
            lock.unlock();

            Result result;
            result.picking=!request.file.empty();
            try {
                if (result.picking) {
                    result.piece=EquipmentLibrary::read(core,request.file);
                } else {
                    index.notice.clear();
                    if (indexed!=request.scan) {
                        auto folder=request.folder.empty() ? desktop::equipmentFolder() : request.folder;
                        if (request.scan.stop_requested()) continue;
                        index.scan(core,folder,request.scan);
                        folderNotice=index.notice;
                        indexed=request.scan;
                    }
                    if (request.job.stop_requested()) continue;
                    index.notice=folderNotice;
                    index.showPage(core,request.page,request.filter,request.query,request.job);
                    result.page=std::move(static_cast<LibraryPage&>(index));
                    result.notice=std::move(index.notice);
                }
            } catch (const std::exception& e) {
                result.notice=e.what();
            }
            lock.lock();
            if (!request.job.stop_requested()) ready=std::move(result);
        }
    }
};
} // namespace wol::studio
