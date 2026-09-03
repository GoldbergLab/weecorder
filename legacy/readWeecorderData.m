function [audio, IR] = readWeecorderData(path, normalizeAudio)
arguments
    path {mustBeText}
    normalizeAudio logical = true
end

fid = fopen(path, 'r');
data = fread(fid, Inf, "uint16");

audio = data(1:2:end);
IR = data(2:2:end);

if normalizeAudio
    audio = audio - mean(audio);
    audio = audio / max(abs(audio));
end
fclose(fid);