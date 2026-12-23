#pragma once
// The terminal, the same on every system: arguments, input and output are UTF-8, and line ends stay as they
// are. Texts for people exist in English and Simplified Chinese; see tr().
#include <string>
#include <vector>

namespace bitlody::cli {

void prepareConsole();                                          // the first thing in main()
std::vector<std::string> argumentsOf(int argc, char** argv);    // without the name of the program

// Any thread; texts of different threads do not mix.
void print(const std::string& text);                            // to the standard output, with a line end
void complain(const std::string& text);                         // to the error output
void showProgress(const std::string& text);                     // replaced by whatever comes next. Only in a terminal
bool outputIsOpen();                                            // false once nobody reads the standard output any more

bool readLine(std::string& line);                               // of the standard input; false at its end
std::string readAll();

void speakChinese(bool chinese);
std::string tr(const char* english, const char* chinese);

// What a program tells the one that has started it.
enum ExitCode { kOk = 0, kFailed = 1, kWrongUsage = 2, kNotReachable = 3 };

}  // namespace bitlody::cli
