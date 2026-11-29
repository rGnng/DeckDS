cmake_minimum_required(VERSION 3.21)

set(ENV{LC_ALL} "C")
string(TIMESTAMP build_time "%Y%m%d|%b %d %Y %H:%M:%S" UTC)
string(REPLACE "|" ";" build_time "${build_time}")
list(GET build_time 0 build_date)
list(GET build_time 1 compiled_at)
string(TOUPPER "${compiled_at}" compiled_at)
file(CONFIGURE OUTPUT "${OUTPUT_FILE}" CONTENT [=[
constexpr char startupTitle[] = "DECKDS:@build_date@";
constexpr char startupCompiledAt[] = "COMPILED AT @compiled_at@";
]=] @ONLY)
