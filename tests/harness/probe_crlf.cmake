# DIL Test probe: does string(REPLACE "\r\n" ...) see what execute_process
# captured from a Windows program's text-mode stdout?
execute_process(COMMAND "${EXE}" -functions OUTPUT_VARIABLE out)
string(LENGTH "${out}" n0)
string(FIND "${out}" "\r\n" crlf)
string(REPLACE "\r\n" "\n" out2 "${out}")
string(LENGTH "${out2}" n1)
message(STATUS "len ${n0} -> ${n1}; first CRLF at ${crlf}")
