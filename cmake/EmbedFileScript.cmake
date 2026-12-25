# Invoked by kompou_embed_text() in script mode. With -DWORDS=ON (kompou_embed_large()) the bytes are written eight to
# a number, little-endian as every system kompou runs on: an eighth of the values for the compiler to read.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" hexlen)
math(EXPR size "${hexlen} / 2")
if(WORDS)
  # Fill the last word with zeros, then swap the bytes of each.
  math(EXPR rest "${hexlen} % 16")
  if(rest)
    math(EXPR fill "16 - ${rest}")
    string(REPEAT "0" ${fill} zeros)
    string(APPEND hex "${zeros}")
  endif()
  set(b "([0-9a-f][0-9a-f])")
  string(REGEX REPLACE "${b}${b}${b}${b}${b}${b}${b}${b}" "0x\\8\\7\\6\\5\\4\\3\\2\\1,\n" words "${hex}")
  file(WRITE "${OUTPUT}"
  "// Generated from ${INPUT}\n"
  "extern const unsigned long long ${SYMBOL}[] = {\n${words}0 };\n"
  "extern const unsigned long long ${SYMBOL}_size = ${size};\n")
  return()
endif()
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
# Break into lines so the compiler does not choke on one giant line.
string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],)(0x[0-9a-f][0-9a-f],))" "\\1\n" bytes "${bytes}")
file(WRITE "${OUTPUT}"
"// Generated from ${INPUT}\n"
"extern const unsigned char ${SYMBOL}[] = {\n${bytes}0x00 };\n"
"extern const unsigned long long ${SYMBOL}_size = ${size};\n")
