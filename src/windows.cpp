#include "windows.hpp"
#include <windows.h>
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <stdexcept>
#include <vector>

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace desktop {
std::string utf8(const fs::path& path) {
    auto text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::string fontPath(const char* name) {
    wchar_t root[MAX_PATH]{};
    GetWindowsDirectoryW(root,MAX_PATH);
    return utf8(fs::path(root)/"Fonts"/name);
}

bool confirmDiscard(GLFWwindow* window,const wchar_t* message) {
    TASKDIALOGCONFIG dialog{sizeof(TASKDIALOGCONFIG)};
    dialog.hwndParent=glfwGetWin32Window(window);
    dialog.pszWindowTitle=L"Voxel Character Studio";
    dialog.pszMainInstruction=message;
    dialog.pszMainIcon=TD_WARNING_ICON;
    dialog.dwFlags=TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons=TDCBF_YES_BUTTON | TDCBF_CANCEL_BUTTON;
    dialog.nDefaultButton=IDCANCEL;
    int choice=IDCANCEL;
    return SUCCEEDED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr)) && choice==IDYES;
}

void error(GLFWwindow* window, const std::string& message) {
    auto text = std::u8string(message.begin(),message.end());
    MessageBoxW(window ? glfwGetWin32Window(window) : nullptr,fs::path(text).c_str(),
                L"Voxel Character Studio",MB_OK | MB_ICONERROR);
}

fs::path preferenceFile() {
    PWSTR folder=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&folder))) return {};
    auto path=fs::path(folder)/L"Voxel Character Studio"/L"preferences.ini";
    CoTaskMemFree(folder);
    return path;
}

fs::path equipmentFolder() {
    PWSTR documents=nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents,0,nullptr,&documents))) return {};
    auto library=fs::path(documents)/L"Voxel Character Studio"/L"Equipment";
    CoTaskMemFree(documents);
    return library;
}

fs::path chooseFile(GLFWwindow* window, bool save, bool vox, bool pair, bool piece, bool body) {
    std::vector<wchar_t> path(32768);
    OPENFILENAMEW picker{sizeof(OPENFILENAMEW)};
    picker.hwndOwner = glfwGetWin32Window(window);
    picker.lpstrFilter = pair ? L"Runtime + editable project (*.wolchar, *.json)\0*.wolchar\0" :
                         vox ? L"MagicaVoxel model (*.vox)\0*.vox\0" :
                         save ? L"Studio project (*.json)\0*.json\0" :
                                L"Studio projects and packages\0*.json;*.wolchar\0";
    picker.lpstrTitle = pair ? L"Export pair - choose a new name for both files" :
                        save ? L"Save studio project" : vox ? L"Import MagicaVoxel model" : L"Open project or package";
    fs::path library;
    if (piece) {
        picker.lpstrTitle=save ? L"Save independent equipment piece" : L"Equipment library";
        picker.lpstrFilter=L"Equipment pieces (*.json)\0*.json\0";
        library=equipmentFolder();
        if (!library.empty()) {
            std::error_code ec;
            fs::create_directories(library,ec);
            if (!ec) picker.lpstrInitialDir=library.c_str();
        }
    }
    if (body) {
        picker.lpstrTitle=save ? L"Save reusable Hero base" : L"Load Hero base";
        picker.lpstrFilter=L"Hero base (*.json)\0*.json\0";
    }
    picker.lpstrDefExt = pair ? L"wolchar" : vox ? L"vox" : L"json";
    picker.lpstrFile = path.data();
    picker.nMaxFile = DWORD(path.size());
    picker.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_EXPLORER |
                   (pair ? 0 : save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    bool chosen = save ? GetSaveFileNameW(&picker) : GetOpenFileNameW(&picker);
    return chosen ? fs::path(path.data()) : fs::path{};
}

std::optional<bool> chooseScale(GLFWwindow* window) {
    const TASKDIALOG_BUTTON buttons[] = {
        {100, L"Keep original voxels (1:1)\nProject saving supports heights of 32 to 96 voxels."},
        {101, L"Normalize to 70 voxels\nFit the standard 1.75 m character height."}};
    TASKDIALOGCONFIG dialog{sizeof(TASKDIALOGCONFIG)};
    dialog.hwndParent = glfwGetWin32Window(window);
    dialog.pszWindowTitle = L"Import MagicaVoxel model";
    dialog.pszMainInstruction = L"Import into Classic (25 mm)";
    dialog.cButtons = 2;
    dialog.pButtons = buttons;
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.nDefaultButton = IDCANCEL;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    int choice = 0;
    if (FAILED(TaskDialogIndirect(&dialog,&choice,nullptr,nullptr))) throw std::runtime_error("Cannot open scale dialog.");
    if (choice == IDCANCEL) return std::nullopt;
    return choice == 101;
}

void capture(const fs::path& path, int width, int height) {
    using Microsoft::WRL::ComPtr;
    auto check = [](HRESULT hr) { if (FAILED(hr)) throw std::runtime_error("Cannot write PNG capture."); };
    std::vector<BYTE> pixels(size_t(width)*height*4);
    glReadPixels(0,0,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels.data());
    for (size_t i = 3; i < pixels.size(); i+=4) pixels[i] = 255;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)));
    check(factory->CreateStream(&stream));
    check(stream->InitializeFromFilename(path.c_str(),GENERIC_WRITE));
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame,nullptr));
    check(frame->Initialize(nullptr));
    check(frame->SetSize(width,height));
    auto format = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&format));
    for (int y = height-1; y >= 0; --y)
        check(frame->WritePixels(1,width*4,width*4,pixels.data()+size_t(y)*width*4));
    check(frame->Commit());
    check(encoder->Commit());
}
} // namespace desktop
