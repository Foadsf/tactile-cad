param(
    [switch]$SkipCore,
    [switch]$SkipOcct,
    [switch]$RunJourneys,
    [string]$JourneyFilter = ""
)

$ErrorActionPreference = "Stop"
$Repo = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Repo "build"
New-Item -ItemType Directory -Force $Build | Out-Null

$Ucrt = "C:\msys64\ucrt64\bin"
$env:PATH = "$Ucrt;$env:PATH"
$Gxx = "$Ucrt\g++.exe"
$Ar  = "$Ucrt\ar.exe"
$Moc = "C:\msys64\ucrt64\share\qt6\bin\moc.exe"
if (-not (Test-Path $Moc)) { $Moc = "$Ucrt\moc-qt6.exe" }

$CoreInc = "-I$Repo\core\include"
$OcctInc = "-IC:\msys64\ucrt64\include\opencascade"
$OcctAdapInc = "-I$Repo\adapters\occt\include"
$QtSrcInc = "-I$Repo\apps\native-qt\src"
$QtFlags = @(
    "-DQT_WIDGETS_LIB", "-DQT_GUI_LIB", "-DQT_CORE_LIB", "-DQT_OPENGLWIDGETS_LIB", "-DQT_OPENGL_LIB",
    "-IC:/msys64/ucrt64/include/qt6",
    "-IC:/msys64/ucrt64/include/qt6/QtWidgets",
    "-IC:/msys64/ucrt64/include/qt6/QtOpenGLWidgets",
    "-IC:/msys64/ucrt64/include/qt6/QtOpenGL",
    "-IC:/msys64/ucrt64/include/qt6/QtGui",
    "-IC:/msys64/ucrt64/include/qt6/QtCore"
)
$OcctLibs = @(
    "-LC:/msys64/ucrt64/lib",
    "-lTKDESTEP", "-lTKXCAF", "-lTKCAF", "-lTKLCAF", "-lTKCDF", "-lTKXSBase", "-lTKHLR",
    "-lTKFillet", "-lTKOffset", "-lTKShHealing", "-lTKBO", "-lTKBool",
    "-lTKPrim", "-lTKMesh", "-lTKTopAlgo", "-lTKGeomAlgo", "-lTKBRep",
    "-lTKGeomBase", "-lTKG3d", "-lTKG2d", "-lTKMath", "-lTKernel"
)
$QtLibs = @("-lQt6OpenGLWidgets", "-lQt6Widgets", "-lQt6OpenGL", "-lQt6Gui", "-lQt6Core", "-lglew32", "-lopengl32")

Push-Location $Repo
try {
    if (-not $SkipCore) {
        Write-Host "== Building core =="
        & $Gxx -std=c++20 -O2 -Wall -Wextra -Werror -Wpedantic $CoreInc -c core/src/c_api.cpp -o build/c_api.o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        & $Ar rcs build/libtactile_cad.a build/c_api.o
    }

    $OcctObjs = @("build/occt_bridge.o")
    if (Test-Path "adapters/occt/src/occt_session.cpp") {
        $OcctObjs += "build/occt_session.o"
    }
    if (-not $SkipOcct) {
        Write-Host "== Building OCCT adapter =="
        & $Gxx -std=c++20 -O2 -Wall -Wextra $CoreInc $OcctAdapInc $OcctInc -c adapters/occt/src/occt_bridge.cpp -o build/occt_bridge.o
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        if (Test-Path "adapters/occt/src/occt_session.cpp") {
            & $Gxx -std=c++20 -O2 -Wall -Wextra $CoreInc $OcctAdapInc $OcctInc -c adapters/occt/src/occt_session.cpp -o build/occt_session.o
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
    }

    Write-Host "== Building Qt6 Studio =="
    $StudioCppFiles = Get-ChildItem -Path "apps/native-qt/src" -Filter "*.cpp" | Where-Object { $_.Name -ne "main.cpp" }
    $StudioObjs = @()
    foreach ($f in $StudioCppFiles) {
        $obj = "build/studio_$($f.BaseName).o"
        & $Gxx -std=c++20 -O1 -Wall -Wextra -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc @QtFlags -c $f.FullName -o $obj
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $StudioObjs += $obj
    }

    & $Gxx -std=c++20 -O1 -Wall -Wextra -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc @QtFlags apps/native-qt/src/main.cpp @StudioObjs build/libtactile_cad.a @OcctObjs @OcctLibs @QtLibs -o build/tcad-studio.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    if ($RunJourneys) {
        Write-Host "== Building test_journeys.exe and test_phase2.exe =="
        & $Moc apps/native-qt/tests/test_journeys.cpp -o build/test_journeys.moc
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        $QtTestFlags = @("-DQT_TESTLIB_LIB", "-IC:/msys64/ucrt64/include/qt6/QtTest")
        & $Gxx -std=c++20 -O1 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc -Ibuild @QtFlags @QtTestFlags apps/native-qt/tests/test_journeys.cpp @StudioObjs build/libtactile_cad.a @OcctObjs @OcctLibs -lQt6Test @QtLibs -o build/test_journeys.exe
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        if (Test-Path "apps/native-qt/tests/test_phase2.cpp") {
            & $Moc apps/native-qt/tests/test_phase2.cpp -o build/test_phase2.moc
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & $Gxx -std=c++20 -O1 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc -Ibuild @QtFlags @QtTestFlags apps/native-qt/tests/test_phase2.cpp @StudioObjs build/libtactile_cad.a @OcctObjs @OcctLibs -lQt6Test @QtLibs -o build/test_phase2.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        if (Test-Path "apps/native-qt/tests/test_phase3.cpp") {
            & $Moc apps/native-qt/tests/test_phase3.cpp -o build/test_phase3.moc
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & $Gxx -std=c++20 -O1 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc -Ibuild @QtFlags @QtTestFlags apps/native-qt/tests/test_phase3.cpp @StudioObjs build/libtactile_cad.a @OcctObjs @OcctLibs -lQt6Test @QtLibs -o build/test_phase3.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        if (Test-Path "apps/native-qt/tests/test_phase4.cpp") {
            & $Moc apps/native-qt/tests/test_phase4.cpp -o build/test_phase4.moc
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
            & $Gxx -std=c++20 -O1 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc -Ibuild @QtFlags @QtTestFlags apps/native-qt/tests/test_phase4.cpp @StudioObjs build/libtactile_cad.a @OcctObjs @OcctLibs -lQt6Test @QtLibs -o build/test_phase4.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        if (Test-Path "apps/native-qt/tests/test_random_sketches.cpp") {
            & $Gxx -std=c++20 -O2 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc apps/native-qt/tests/test_random_sketches.cpp build/studio_document_session.o build/libtactile_cad.a @OcctObjs @OcctLibs -o build/test_random_sketches.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
        if (Test-Path "apps/native-qt/tests/test_random_histories.cpp") {
            & $Gxx -std=c++20 -O2 -DTCAD_HAS_OCCT=1 $CoreInc $OcctAdapInc $QtSrcInc apps/native-qt/tests/test_random_histories.cpp build/studio_document_session.o build/libtactile_cad.a @OcctObjs @OcctLibs -o build/test_random_histories.exe
            if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
        }
    }

    Write-Host "== Deploying standalone DLL closure beside build/tcad-studio.exe =="
    python scripts/deploy_studio_windows.py build/tcad-studio.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

    if ($RunJourneys) {
        $outLog = Join-Path $Build "journeys_latest.txt"
        $argsList = @("-o", "$outLog,txt")
        if ($JourneyFilter -ne "") { $argsList = @($JourneyFilter) + $argsList }
        & .\build\test_journeys.exe @argsList
        $rc = $LASTEXITCODE
        Get-Content $outLog
        Write-Host "JOURNEYS_EXIT=$rc"
        exit $rc
    }
} finally {
    Pop-Location
}
