import os, re, struct, sys
src = open(sys.argv[1]).read()
os.makedirs(sys.argv[2], exist_ok=True)
for name, body in re.findall(r'k(\w+)\[\] = \{(.*?)\};', src, re.S):
    words = [int(x, 16) for x in re.findall(r'0x[0-9a-f]{8}', body)]
    open(os.path.join(sys.argv[2], name + '.spv'), 'wb').write(struct.pack('<%dI' % len(words), *words))
print('extracted', len(os.listdir(sys.argv[2])))
