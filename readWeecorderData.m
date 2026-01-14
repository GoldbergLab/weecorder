function data = readWeecorderData(path, normalize)
arguments
    path {mustBeText}
    normalize logical = true
end

fid = fopen(path, 'r');
data = fread(fid, Inf, "uint16");
if normalize
    data = data - mean(data);
    data = data / max(abs(data));
end
fclose(fid);