#include "commands.hpp"

#include <algorithm>
#include <array>

namespace toolb {
namespace {

constexpr std::array<CommandInfo, 101> Commands{{
    {"ar", "usage: ar KEY ARCHIVE [FILE]...\n"
     "Maintain ar archives.\n", runAr},
    {"b2sum", "usage: b2sum [-c] [FILE]...\n"
     "Compute or check BLAKE2b digests.\n", runB2sum},
    {"base32", "usage: base32 [-d] [-w COLS] [FILE]\n"
     "Encode or decode base32.\n", runBase32},
    {"base64", "usage: base64 [-d] [-w COLS] [FILE]\n"
     "Encode or decode base64.\n", runBase64},
    {"basename", "usage: basename NAME [SUFFIX]\n"
     "Strip directory and suffix from a name.\n", runBasename},
    {"cal", "usage: cal [MONTH YEAR]\n"
     "Print a calendar.\n", runCal},
    {"cat", "usage: cat [FILE]...\n"
     "Concatenate files to standard output.\n", runCat},
    {"chmod", "usage: chmod [-R] MODE PATH...\n"
     "Change file modes.\n", runChmod},
    {"cksum", "usage: cksum [FILE]...\n"
     "Print POSIX CRC checksums and byte counts.\n", runCksum},
    {"cmp", "usage: cmp [-s] FILE1 [FILE2]\n"
     "Compare two files byte by byte.\n", runCmp},
    {"colrm", "usage: colrm [START [END]]\n"
     "Remove columns.\n", runColrm},
    {"column", "usage: column [-t] [-s SEPS] [-o OSEP] [-c WIDTH] [FILE]\n"
     "Format lines into columns.\n", runColumn},
    {"comm", "usage: comm [-123] FILE1 FILE2\n"
     "Compare two sorted files line by line.\n", runComm},
    {"cp", "usage: cp [-r] [-p] SRC... DEST\n"
     "Copy files and directories.\n", runCp},
    {"cpio", "usage: cpio -o|-i|-t [-d] [-v]\n"
     "Copy files to and from newc archives.\n", runCpio},
    {"crc32", "usage: crc32 [FILE]...\n"
     "Compute CRC-32 checksums.\n", runCrc32},
    {"csplit", "usage: csplit [-f PREFIX] [-n DIGITS] FILE PATTERN...\n"
     "Split a file at line numbers or matching lines.\n", runCsplit},
    {"cut", "usage: cut -b LIST | -f LIST [-d SEP] [-s] [FILE]\n"
     "Select bytes or fields of each line.\n", runCut},
    {"date", "usage: date [-u] [-d @EPOCH] [+FORMAT]\n"
     "Print a date and time (UTC).\n", runDate},
    {"dc", "usage: dc [FILE]...\n"
     "Stack calculator on 64-bit integers.\n", runDc},
    {"dd", "usage: dd [if=FILE] [of=FILE] [bs=SIZE] [count=N] [skip=N] [seek=N] [conv=LIST]\n"
     "Copy and convert blocks.\n", runDd},
    {"diff", "usage: diff [-u] FILE1 FILE2\n"
     "Compare files line by line.\n", runDiff},
    {"dirname", "usage: dirname NAME\n"
     "Strip the last component from a name.\n", runDirname},
    {"dos2unix", "usage: dos2unix [FILE]\n"
     "Convert CR LF to LF.\n", runDos2unix},
    {"du", "usage: du [-a] [-s] [PATH]...\n"
     "Summarize apparent sizes.\n", runDu},
    {"echo", "usage: echo [-n] [ARG]...\n"
     "Print arguments.\n", runEcho},
    {"env", "usage: env [-i] [-u NAME]... [NAME=VALUE]...\n"
     "Print a modified environment.\n", runEnv},
    {"expand", "usage: expand [-t N] [FILE]\n"
     "Convert tabs to spaces.\n", runExpand},
    {"expr", "usage: expr EXPRESSION\n"
     "Evaluate an expression.\n", runExpr},
    {"factor", "usage: factor [NUMBER]...\n"
     "Print prime factors.\n", runFactor},
    {"false", "usage: false\n"
     "Exit with status 1.\n", runFalse},
    {"find", "usage: find [PATH]... [EXPRESSION]\n"
     "Search directory trees.\n", runFind},
    {"fmt", "usage: fmt [-w WIDTH] [FILE]\n"
     "Fill paragraphs.\n", runFmt},
    {"fold", "usage: fold [-s] [-w WIDTH] [FILE]\n"
     "Wrap long lines.\n", runFold},
    {"grep", "usage: grep [-Fvcn] PATTERN [FILE]\n"
     "Print lines that contain a literal pattern.\n", runGrep},
    {"gunzip", "usage: gunzip [-c] [-k] [-f] [FILE]...\n"
     "Decompress files.\n", runGunzip},
    {"gzip", "usage: gzip [-c] [-d] [-k] [-f] [FILE]...\n"
     "Compress or decompress files.\n", runGzip},
    {"head", "usage: head [-n COUNT] [FILE]\n"
     "Print the first lines of the input.\n", runHead},
    {"hex", "usage: hex [-d] [FILE]\n"
     "Encode or decode hexadecimal.\n", runHex},
    {"hexdump", "usage: hexdump [-C] [FILE]\n"
     "Dump bytes in hexadecimal.\n", runHexdump},
    {"iconv", "usage: iconv -f FROM -t TO [FILE]\n"
     "Convert between character encodings.\n", runIconv},
    {"join", "usage: join [-t SEP] [-1 FIELD] [-2 FIELD] [-a N] [-v N] FILE1 FILE2\n"
     "Join lines of two sorted files on a common field.\n", runJoin},
    {"link", "usage: link FILE1 FILE2\n"
     "Create a hard link.\n", runLink},
    {"ln", "usage: ln [-s] [-f] TARGET... [DEST]\n"
     "Make links.\n", runLn},
    {"look", "usage: look [-f] STRING FILE\n"
     "Print lines with a prefix.\n", runLook},
    {"ls", "usage: ls [-a] [-l] [-d] [PATH]...\n"
     "List directory contents.\n", runLs},
    {"md5sum", "usage: md5sum [-c] [FILE]...\n"
     "Compute or check MD5 digests.\n", runMd5sum},
    {"mkdir", "usage: mkdir [-p] [-m MODE] DIR...\n"
     "Create directories.\n", runMkdir},
    {"mkfifo", "usage: mkfifo [-m MODE] NAME...\n"
     "Create named pipes.\n", runMkfifo},
    {"mv", "usage: mv SRC... DEST\n"
     "Move or rename files.\n", runMv},
    {"nl", "usage: nl [-b a|t] [-w WIDTH] [-s SEP] [FILE]\n"
     "Number lines.\n", runNl},
    {"numfmt", "usage: numfmt [-f UNIT] [-t UNIT] [NUMBER]...\n"
     "Convert numbers to and from unit suffixes.\n", runNumfmt},
    {"od", "usage: od [-A RADIX] [-t TYPE] [FILE]\n"
     "Dump bytes in octal, decimal, hex or characters.\n", runOd},
    {"paste", "usage: paste [-s] [-d LIST] [FILE]...\n"
     "Merge lines of files.\n", runPaste},
    {"patch", "usage: patch [-p N] [-R] [-i PATCHFILE] [FILE]\n"
     "Apply a unified diff.\n", runPatch},
    {"pathchk", "usage: pathchk [-p] PATH...\n"
     "Check path names.\n", runPathchk},
    {"primes", "usage: primes START STOP\n"
     "Print primes in a range.\n", runPrimes},
    {"printenv", "usage: printenv [NAME]...\n"
     "Print environment variables.\n", runPrintenv},
    {"printf", "usage: printf FORMAT [ARG]...\n"
     "Format and print data.\n", runPrintf},
    {"pwd", "usage: pwd\n"
     "Print the current directory.\n", runPwd},
    {"readlink", "usage: readlink PATH...\n"
     "Print symbolic link targets.\n", runReadlink},
    {"realpath", "usage: realpath PATH...\n"
     "Print canonical absolute paths.\n", runRealpath},
    {"rev", "usage: rev [FILE]\n"
     "Reverse the bytes of each line.\n", runRev},
    {"rm", "usage: rm [-r] [-f] PATH...\n"
     "Remove files and directories.\n", runRm},
    {"rmdir", "usage: rmdir [-p] DIR...\n"
     "Remove empty directories.\n", runRmdir},
    {"sed", "usage: sed [-n] SCRIPT [FILE]\n"
     "Stream editor (subset).\n", runSed},
    {"seq", "usage: seq [-w] [-s SEP] [FIRST [INCR]] LAST\n"
     "Print a sequence of integers.\n", runSeq},
    {"sha1sum", "usage: sha1sum [-c] [FILE]...\n"
     "Compute or check SHA-1 digests.\n", runSha1sum},
    {"sha256sum", "usage: sha256sum [-c] [FILE]...\n"
     "Compute or check SHA-256 digests.\n", runSha256sum},
    {"sha512sum", "usage: sha512sum [-c] [FILE]...\n"
     "Compute or check SHA-512 digests.\n", runSha512sum},
    {"shuf", "usage: shuf [-n COUNT] [-s SEED] [-i LO-HI | FILE]\n"
     "Shuffle lines.\n", runShuf},
    {"sleep", "usage: sleep SECONDS\n"
     "Pause for a time.\n", runSleep},
    {"sort", "usage: sort [-rnu] [-k FIELD] [-t SEP] [FILE]...\n"
     "Sort lines.\n", runSort},
    {"split", "usage: split [-l LINES | -b BYTES] [-a LEN] [FILE [PREFIX]]\n"
     "Split a file into pieces.\n", runSplit},
    {"stat", "usage: stat [-L] [-c FORMAT] PATH...\n"
     "Print file status.\n", runStat},
    {"strings", "usage: strings [-n MIN] [FILE]\n"
     "Print runs of printable bytes.\n", runStrings},
    {"sum", "usage: sum [-r | -s] [FILE]...\n"
     "Compute BSD or System V checksums.\n", runSum},
    {"tac", "usage: tac [FILE]\n"
     "Print lines in reverse order.\n", runTac},
    {"tail", "usage: tail [-n COUNT] [FILE]\n"
     "Print the last lines of the input.\n", runTail},
    {"tar", "usage: tar -c|-t|-x [-v] [-f ARCHIVE] [-C DIR] [PATH]...\n"
     "Create, list or extract ustar archives.\n", runTar},
    {"tee", "usage: tee [-a] [FILE]...\n"
     "Copy standard input to standard output and files.\n", runTee},
    {"test", "usage: test EXPRESSION\n"
     "Evaluate a conditional expression.\n", runTest},
    {"touch", "usage: touch [-c] [-d @EPOCH] FILE...\n"
     "Create files or set their times.\n", runTouch},
    {"tr", "usage: tr [-ds] SET1 [SET2]\n"
     "Translate, delete or squeeze bytes.\n", runTr},
    {"tree", "usage: tree [-a] [-d] [PATH]\n"
     "Print a directory tree.\n", runTree},
    {"true", "usage: true\n"
     "Exit with status 0.\n", runTrue},
    {"truncate", "usage: truncate -s SIZE FILE...\n"
     "Set file sizes.\n", runTruncate},
    {"tsort", "usage: tsort [FILE]\n"
     "Topological sort.\n", runTsort},
    {"tty", "usage: tty [-s]\n"
     "Print the terminal name.\n", runTty},
    {"unexpand", "usage: unexpand [-a] [-t N] [FILE]\n"
     "Convert blanks to tabs.\n", runUnexpand},
    {"uniq", "usage: uniq [-cdu] [FILE]\n"
     "Report or omit repeated adjacent lines.\n", runUniq},
    {"unix2dos", "usage: unix2dos [FILE]\n"
     "Convert LF to CR LF.\n", runUnix2dos},
    {"unlink", "usage: unlink FILE\n"
     "Remove a directory entry.\n", runUnlink},
    {"unvis", "usage: unvis [FILE]\n"
     "Decode vis escapes.\n", runUnvis},
    {"uudecode", "usage: uudecode [-o OUTFILE] [FILE]\n"
     "Decode a uuencoded file.\n", runUudecode},
    {"uuencode", "usage: uuencode [FILE] NAME\n"
     "Encode a file for transmission.\n", runUuencode},
    {"vis", "usage: vis [-o] [FILE]\n"
     "Show non-printing bytes as escapes.\n", runVis},
    {"wc", "usage: wc [-lwc] [FILE]\n"
     "Count lines, words and bytes.\n", runWc},
    {"xxd", "usage: xxd [-p] [-r] [-c COLS] [FILE]\n"
     "Make or reverse a hex dump.\n", runXxd},
    {"yes", "usage: yes [STRING]...\n"
     "Print a line repeatedly.\n", runYes},
    {"zcat", "usage: zcat [FILE]...\n"
     "Decompress to standard output.\n", runZcat},
}};

}  // namespace

std::span<const CommandInfo> allCommands() { return Commands; }

const CommandInfo* findCommand(std::string_view name) {
    const auto place = std::ranges::lower_bound(Commands, name, {}, &CommandInfo::name);
    return place != Commands.end() && place->name == name ? &*place : nullptr;
}

}  // namespace toolb
