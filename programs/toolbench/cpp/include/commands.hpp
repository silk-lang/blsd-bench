// All commands. Each one returns its exit status, and may throw `Exit` or `FileError`.
#pragma once

#include <span>
#include <string_view>

#include "options.hpp"

namespace toolb {

struct CommandInfo {
    std::string_view name, help;
    int (*run)(Args args);
};

/// Sorted by name.
std::span<const CommandInfo> allCommands();
/// Null if there is none with that name.
const CommandInfo* findCommand(std::string_view name);

int runAr(Args args);
int runB2sum(Args args);
int runBase32(Args args);
int runBase64(Args args);
int runBasename(Args args);
int runCal(Args args);
int runCat(Args args);
int runChmod(Args args);
int runCksum(Args args);
int runCmp(Args args);
int runColrm(Args args);
int runColumn(Args args);
int runComm(Args args);
int runCp(Args args);
int runCpio(Args args);
int runCrc32(Args args);
int runCsplit(Args args);
int runCut(Args args);
int runDate(Args args);
int runDc(Args args);
int runDd(Args args);
int runDiff(Args args);
int runDirname(Args args);
int runDos2unix(Args args);
int runDu(Args args);
int runEcho(Args args);
int runEnv(Args args);
int runExpand(Args args);
int runExpr(Args args);
int runFactor(Args args);
int runFalse(Args args);
int runFind(Args args);
int runFmt(Args args);
int runFold(Args args);
int runGrep(Args args);
int runGunzip(Args args);
int runGzip(Args args);
int runHead(Args args);
int runHex(Args args);
int runHexdump(Args args);
int runIconv(Args args);
int runJoin(Args args);
int runLink(Args args);
int runLn(Args args);
int runLook(Args args);
int runLs(Args args);
int runMd5sum(Args args);
int runMkdir(Args args);
int runMkfifo(Args args);
int runMv(Args args);
int runNl(Args args);
int runNumfmt(Args args);
int runOd(Args args);
int runPaste(Args args);
int runPatch(Args args);
int runPathchk(Args args);
int runPrimes(Args args);
int runPrintenv(Args args);
int runPrintf(Args args);
int runPwd(Args args);
int runReadlink(Args args);
int runRealpath(Args args);
int runRev(Args args);
int runRm(Args args);
int runRmdir(Args args);
int runSed(Args args);
int runSeq(Args args);
int runSha1sum(Args args);
int runSha256sum(Args args);
int runSha512sum(Args args);
int runShuf(Args args);
int runSleep(Args args);
int runSort(Args args);
int runSplit(Args args);
int runStat(Args args);
int runStrings(Args args);
int runSum(Args args);
int runTac(Args args);
int runTail(Args args);
int runTar(Args args);
int runTee(Args args);
int runTest(Args args);
int runTouch(Args args);
int runTr(Args args);
int runTree(Args args);
int runTrue(Args args);
int runTruncate(Args args);
int runTsort(Args args);
int runTty(Args args);
int runUnexpand(Args args);
int runUniq(Args args);
int runUnix2dos(Args args);
int runUnlink(Args args);
int runUnvis(Args args);
int runUudecode(Args args);
int runUuencode(Args args);
int runVis(Args args);
int runWc(Args args);
int runXxd(Args args);
int runYes(Args args);
int runZcat(Args args);

}  // namespace toolb
