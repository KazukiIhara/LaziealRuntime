return function(runtimeDirectory, projectDirectory, outputDirectory, levelDataDirectory, playProject, playExecutable)
    local defineEditor = dofile(runtimeDirectory .. "/Tools/EditorProject.lua")
    defineEditor("LevelEditor", runtimeDirectory, projectDirectory, outputDirectory, "--level-data-directory", levelDataDirectory)

    if playProject and playExecutable then
        local function debuggerPath(filePath)
            return '"$(ProjectDir)' .. path.translate(path.getrelative(projectDirectory, filePath), "\\") .. '"'
        end
        debugargs {
            "--play-project", debuggerPath(playProject),
            "--play-executable", debuggerPath(playExecutable),
        }
    end

    includedirs { runtimeDirectory .. "/Tools/LevelEditor/Externals/ImGuizmo" }

    local editorAssets = path.translate(path.getrelative(projectDirectory, runtimeDirectory .. "/Tools/LevelEditor/Assets"), "\\")
    postbuildcommands {
        'xcopy /E /I /Y /D "$(ProjectDir)' .. editorAssets .. '" "$(TargetDir)Assets\\Editor"',
    }

    filter "files:**/ImGuizmo.cpp"
        disablewarnings { "4245" }
    filter {}
end
