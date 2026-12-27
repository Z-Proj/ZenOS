#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>
#include <SDL.h>
#include "imgui/imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl2.h"
#include <GLES2/gl2.h>

extern "C" bool zen_dialog(SDL_Window *window, char *buf, size_t size, bool save,
                           const char *title, const char *path)
{
    static std::string dir;
    std::string name = path ? path : "";
    if (dir.empty()) {
        char cwd[1024];
        dir = getcwd(cwd, sizeof(cwd)) ? cwd : "/";
    }
    size_t slash = name.rfind('/');
    if (slash != std::string::npos) {
        dir = name.substr(0, slash + 1);
        name = name.substr(slash + 1);
    }

    SDL_Window *parent = window;
    SDL_GLContext gl = SDL_GL_GetCurrentContext();
    window = SDL_CreateWindow(title ? title : (save ? "Save" : "Open"), SDL_WINDOWPOS_CENTERED,
                              SDL_WINDOWPOS_CENTERED, 640, 480, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!window) return false;
    SDL_GL_MakeCurrent(window, gl);
    Uint32 id = SDL_GetWindowID(window);

    ImGuiContext *previous = ImGui::GetCurrentContext();
    ImGuiContext *context = ImGui::CreateContext();
    ImGui::SetCurrentContext(context);
    ImGui::GetIO().IniFilename = NULL;
    ImGui_ImplSDL2_InitForOpenGL(window, SDL_GL_GetCurrentContext());
    ImGui_ImplOpenGL3_Init("#version 100");

    int result = 0;
    while (!result) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            Uint32 from = id;
            switch (event.type) {
            case SDL_WINDOWEVENT: from = event.window.windowID; break;
            case SDL_KEYDOWN:
            case SDL_KEYUP: from = event.key.windowID; break;
            case SDL_TEXTINPUT: from = event.text.windowID; break;
            case SDL_MOUSEMOTION: from = event.motion.windowID; break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: from = event.button.windowID; break;
            case SDL_MOUSEWHEEL: from = event.wheel.windowID; break;
            }
            if (from != id) continue;
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT ||
                (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE))
                result = -1;
        }
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("dialog", NULL, ImGuiWindowFlags_NoDecoration);
        ImGui::Text("%s: %s", title ? title : (save ? "Save" : "Open"), dir.c_str());

        std::vector<std::pair<bool, std::string>> entries;
        if (DIR *d = opendir(dir.c_str())) {
            while (dirent *e = readdir(d)) {
                std::string entry = e->d_name;
                if (entry == "." || entry == "..") continue;
                struct stat st;
                bool folder = !stat((dir + "/" + entry).c_str(), &st) && S_ISDIR(st.st_mode);
                entries.emplace_back(!folder, entry);
            }
            closedir(d);
        }
        std::sort(entries.begin(), entries.end());

        std::string next;
        ImGui::BeginChild("files", ImVec2(0, -70), true);
        if (ImGui::Selectable("../")) {
            std::string parent = dir;
            while (parent.size() > 1 && parent.back() == '/') parent.pop_back();
            size_t cut = parent.rfind('/');
            next = cut == 0 || cut == std::string::npos ? "/" : parent.substr(0, cut);
        }
        for (auto &entry : entries) {
            std::string label = entry.first ? entry.second : entry.second + "/";
            if (ImGui::Selectable(label.c_str(), name == entry.second)) {
                if (entry.first) name = entry.second;
                else next = dir + (dir.back() == '/' ? "" : "/") + entry.second;
            }
        }
        ImGui::EndChild();
        if (!next.empty()) dir = next;

        char text[512];
        snprintf(text, sizeof(text), "%s", name.c_str());
        if (ImGui::InputText("Name", text, sizeof(text))) name = text;
        if (ImGui::Button(save ? "Save" : "Open") && !name.empty()) result = 1;
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) result = -1;
        ImGui::End();
        ImGui::Render();

        int w, h;
        SDL_GL_GetDrawableSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(window);
        SDL_Delay(8);
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext(context);
    ImGui::SetCurrentContext(previous);
    SDL_DestroyWindow(window);
    SDL_GL_MakeCurrent(parent, gl);
    if (result != 1) return false;
    snprintf(buf, size, "%s%s%s", dir.c_str(), dir.back() == '/' ? "" : "/", name.c_str());
    return true;
}
