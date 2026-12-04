"""SubCue 句级 TTS 批次协议；离线运行，不安装依赖或注册云音色。"""
import contextlib
import hashlib
import importlib.metadata
import json
import math
import re
import os
from pathlib import Path
import struct
import sys
import tempfile
import time
import uuid
import wave
import socket
import gc
import traceback

os.environ['HF_HUB_OFFLINE'] = '1'
os.environ['TRANSFORMERS_OFFLINE'] = '1'
os.environ['HF_HUB_DISABLE_TELEMETRY'] = '1'
sys.dont_write_bytecode = True


def deny_network(*args, **kwargs):
    raise RuntimeError('本地 TTS 严格离线，不允许联网或自动下载依赖。')


socket.socket.connect = deny_network
socket.socket.connect_ex = deny_network
socket.create_connection = deny_network
for stream in (sys.stdin, sys.stdout, sys.stderr):
    if hasattr(stream, 'reconfigure'):
        stream.reconfigure(encoding='utf-8')


def emit(event):
    print(json.dumps(event, ensure_ascii=False, allow_nan=False), flush=True)


def digest(path):
    result = hashlib.sha256()
    with open(path, 'rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            result.update(block)
    return result.hexdigest()


def preflight(directory):
    root = Path(directory)
    if not root.is_absolute() or not root.is_dir():
        raise ValueError('请配置本地 Qwen Base 模型目录，不能使用远程模型 ID。')
    required = ('config.json', 'generation_config.json', 'tokenizer_config.json', 'vocab.json', 'merges.txt',
                'preprocessor_config.json', 'model.safetensors', 'speech_tokenizer/config.json',
                'speech_tokenizer/preprocessor_config.json', 'speech_tokenizer/model.safetensors')
    manifest = {}
    for file in required:
        if not (root / file).is_file() or (root / file).stat().st_size == 0:
            raise ValueError('缺少本地模型文件：' + file)
        manifest[file] = {'size': (root / file).stat().st_size}
    config = json.loads((root / 'config.json').read_text(encoding='utf-8'))
    if config.get('tts_model_type') != 'base' or config.get('tokenizer_type') != 'qwen3_tts_tokenizer_12hz' or config.get('tts_model_size') != '0b6':
        raise ValueError('首版仅接入 Qwen 12Hz Base，不能混用其它型号能力。')
    language_ids = config.get('talker_config', {}).get('codec_language_id', {})
    if any(language not in language_ids for language in ('chinese', 'english', 'japanese')):
        raise ValueError('实际权重配置缺少中英日语言标识，不能按系列宣传启用。')
    packages = {}
    for package in ('qwen-tts', 'torch', 'torchaudio', 'transformers', 'soundfile', 'librosa', 'huggingface-hub', 'tokenizers', 'safetensors'):
        packages[package] = importlib.metadata.version(package)
    from packaging.requirements import Requirement
    incompatible = []
    for owner in ('qwen-tts', 'transformers', 'torch', 'torchaudio'):
        for declared in importlib.metadata.requires(owner) or []:
            requirement = Requirement(declared)
            if requirement.marker and not requirement.marker.evaluate({'extra': ''}):
                continue
            try:
                actual = importlib.metadata.version(requirement.name)
            except importlib.metadata.PackageNotFoundError:
                actual = 'missing'
            if actual == 'missing' or (requirement.specifier and not requirement.specifier.contains(actual, prereleases=True)):
                incompatible.append({'owner': owner, 'requirement': declared, 'actual': actual})
    if incompatible:
        raise ValueError('独立环境依赖声明不匹配，不加载模型：' + json.dumps(incompatible, ensure_ascii=False))
    for file in required:
        manifest[file]['sha256'] = digest(root / file)
    profile = {'attention': 'sdpa', 'talkerPrecision': 'bf16-if-supported-else-fp16', 'tokenizerPrecision': 'float32', 'nonStreamingMode': False,
               'chineseTalkerDoSample': False, 'chineseRepetitionPenalty': 1.15, 'crossLanguageXVectorOnly': True}
    identity = hashlib.sha256(json.dumps({'files': manifest, 'packages': packages, 'profile': profile}, sort_keys=True).encode()).hexdigest()
    return {'modelType': 'base', 'packages': packages, 'weightsLoaded': False, 'manifest': manifest,
            'modelVersion': 'sha256:' + identity, 'offline': True, 'inferenceProfile': profile, 'languages': ['Chinese', 'English', 'Japanese']}


def validate_jobs(jobs, mock, transcript_required=True, index_controls=False, languages=('Chinese',), gpt_controls=False):
    if not isinstance(jobs, list) or not jobs or len(jobs) > 500:
        raise ValueError('批次需要 1–500 个句级任务。')
    ids = set()
    for job in jobs:
        identity = str(uuid.UUID(job['jobId']))
        if uuid.UUID(identity).int == 0 or identity != job['jobId'] or identity in ids:
            raise ValueError('任务 UUID 重复或格式不规范。')
        ids.add(identity)
        if mock and job.get('simulate', '') not in ('', 'crash', 'oom', 'delay', 'invalid_audio', 'silence'):
            raise ValueError('未知 Mock 故障类型。')
        if not isinstance(job.get('spokenText'), str) or not job['spokenText'].strip() or len(job['spokenText']) > 4096:
            raise ValueError('句级朗读文本为空或超过 4096 字符，请重新分段。')
        if not index_controls and re.search(r'<[^<>|]+\|[^<>|]+>', job['spokenText']):
            raise ValueError('当前引擎不支持 Index 发音标注，请修改朗读文本。')
        if len(job.get('inputHash', '')) != 64 or len(bytes.fromhex(job['inputHash'])) != 32:
            raise ValueError('生成输入指纹无效。')
        if job.get('language', 'Chinese') not in languages or (not mock and job.get('referenceLanguage', 'Chinese') not in languages):
            raise ValueError('当前引擎尚未接入所选目标／参考语言，不自动猜测或切换引擎。')
        parameters = job.get('parameters', {})
        if not isinstance(parameters, dict) or set(parameters) - ({'seed', 'durationFactor', 'emotion', 'emotionStrength'} if index_controls else {'seed', 'speedFactor'} if gpt_controls else {'seed'}):
            raise ValueError('当前引擎不支持这些参数，不能假定已生效。')
        if 'seed' in parameters and (type(parameters['seed']) is not int or not 0 <= parameters['seed'] <= 0x7fffffff):
            raise ValueError('seed 必须是 0–2147483647 的整数。')
        if 'durationFactor' in parameters and (type(parameters['durationFactor']) not in (int, float) or not 0.5 <= parameters['durationFactor'] <= 2):
            raise ValueError('Index 时长倍率必须为 0.5～2 的有限数值。')
        if 'speedFactor' in parameters and (type(parameters['speedFactor']) not in (int, float) or not 0.5 <= parameters['speedFactor'] <= 2):
            raise ValueError('GPT 语速倍率必须为 0.5～2 的有限数值。')
        if ('emotion' in parameters) != ('emotionStrength' in parameters):
            raise ValueError('情绪类别与强度必须同时提供。')
        if 'emotion' in parameters and (parameters['emotion'] not in ('happy', 'angry', 'sad', 'afraid', 'disgusted', 'depressed', 'surprised', 'calm')
            or type(parameters['emotionStrength']) not in (int, float) or not 0 < parameters['emotionStrength'] <= 1):
            raise ValueError('Index 情绪类别或强度无效。')
        if not mock:
            reference = Path(job.get('referencePath', ''))
            if not reference.is_absolute() or not reference.is_file() or (transcript_required and not job.get('referenceText', '').strip()):
                raise ValueError('本地克隆需要参考文件和已审核转写，不接受 URL。')
            if digest(reference) != job.get('referenceSha256'):
                raise ValueError('参考音频内容变化，未生成。')


def publish(root, job, writer):
    final = root / (job['jobId'] + '.wav')
    descriptor, temporary = tempfile.mkstemp(prefix='.tts-', suffix='.part', dir=root)
    os.close(descriptor)
    try:
        specification = writer(temporary)
        # 创建硬链接保证原子发布且不覆盖已有任务结果。
        os.link(temporary, final)
        return final, specification
    finally:
        os.unlink(temporary)


def mock_audio(path, simulation):
    if simulation == 'invalid_audio':
        Path(path).write_bytes(b'clearly marked invalid mock audio')
        return {'sampleRate': 0, 'channels': 0, 'sampleCount': 0}
    rate, count = 24000, 12000
    with wave.open(path, 'wb') as output:
        output.setparams((1, 2, rate, 0, 'NONE', 'not compressed'))
        for begin in range(0, count, 1024):
            block = [0 if simulation == 'silence' else int(2000 * math.sin(2 * math.pi * 440 * index / rate))
                     for index in range(begin, min(begin + 1024, count))]
            output.writeframesraw(struct.pack('<' + 'h' * len(block), *block))
    return {'sampleRate': rate, 'channels': 1, 'sampleCount': count}


def is_cross_language(job):
    # 跨语种克隆时若继续走 ICL 续写，会把参考语种的声学码本与文本直接拼入前文，导致目标语种带明显参考语种口音。
    return job.get('referenceLanguage', 'Chinese') != job.get('language', 'Chinese')


def prompt_cache_key(job, model_version):
    x_vector_only = is_cross_language(job)
    identity = {'format': 'subcue-qwen-prompt-v1', 'modelVersion': model_version,
                'referenceSha256': job['referenceSha256'],
                'referenceText': '' if x_vector_only else job['referenceText'],
                'referenceLanguage': job.get('referenceLanguage', 'Chinese'),
                'processing': {'inputDtype': 'float32', 'xVectorOnly': x_vector_only, 'icl': not x_vector_only}}
    return hashlib.sha256(json.dumps(identity, ensure_ascii=False, sort_keys=True).encode('utf-8')).hexdigest()


def prompt_tensor(value):
    import numpy as np
    tensor = value.detach().cpu().contiguous()
    if str(tensor.dtype) == 'torch.bfloat16':
        tensor = tensor.float()
    array = tensor.numpy()
    if not array.size or not np.isfinite(array).all():
        raise ValueError('Qwen 参考特征为空或含非有限值。')
    return array


def save_cached_prompt(session, key, job, items):
    root = session['diskCache']
    tensors_path = root / (key + '.safetensors')
    metadata_path = root / (key + '.json')
    try:
        x_vector_only = is_cross_language(job)
        if len(items) != 1 or bool(items[0].x_vector_only_mode) != x_vector_only or bool(items[0].icl_mode) != (not x_vector_only):
            return False
        root.mkdir(parents=True, exist_ok=True)
        item = items[0]
        if x_vector_only:
            arrays = {'ref_spk_embedding': prompt_tensor(item.ref_spk_embedding)}
            if arrays['ref_spk_embedding'].ndim != 1:
                raise ValueError('Qwen 参考特征形状不受支持。')
        else:
            arrays = {'ref_code': prompt_tensor(item.ref_code), 'ref_spk_embedding': prompt_tensor(item.ref_spk_embedding)}
            if arrays['ref_code'].ndim not in (1, 2) or arrays['ref_spk_embedding'].ndim != 1:
                raise ValueError('Qwen 参考特征形状不受支持。')
        from safetensors.numpy import save_file
        descriptor, temporary = tempfile.mkstemp(prefix='.prompt-', suffix='.safetensors', dir=root)
        os.close(descriptor)
        try:
            save_file(arrays, temporary)
            if os.path.getsize(temporary) > 64 * 1024 * 1024:
                raise ValueError('Qwen 参考特征缓存超过 64 MiB。')
            os.replace(temporary, tensors_path)
        finally:
            if os.path.exists(temporary):
                os.unlink(temporary)
        metadata = {'format': 'subcue-qwen-prompt-v1', 'key': key,
                    'modelVersion': session['checked']['modelVersion'],
                    'referenceSha256': job['referenceSha256'],
                    'referenceText': '' if x_vector_only else item.ref_text,
                    'xVectorOnlyMode': x_vector_only, 'iclMode': not x_vector_only,
                    'tensorSha256': digest(tensors_path)}
        descriptor, temporary = tempfile.mkstemp(prefix='.prompt-', suffix='.json', dir=root)
        with os.fdopen(descriptor, 'w', encoding='utf-8') as output:
            json.dump(metadata, output, ensure_ascii=False, allow_nan=False)
            output.flush()
            os.fsync(descriptor)
        os.replace(temporary, metadata_path)
        entries = sorted(root.glob('*.safetensors'), key=lambda path: path.stat().st_mtime)
        total = sum(path.stat().st_size for path in entries)
        for path in entries:
            if total <= 512 * 1024 * 1024:
                break
            size = path.stat().st_size
            path.unlink(missing_ok=True)
            path.with_suffix('.json').unlink(missing_ok=True)
            total -= size
        return True
    except Exception:
        if 'temporary' in locals() and os.path.exists(temporary):
            os.unlink(temporary)
        return False


def load_cached_prompt(session, job):
    key = prompt_cache_key(job, session['checked']['modelVersion'])
    x_vector_only = is_cross_language(job)
    root = session['diskCache']
    tensors_path = root / (key + '.safetensors')
    metadata_path = root / (key + '.json')
    if not tensors_path.is_file() or not metadata_path.is_file():
        return None
    try:
        if (tensors_path.is_symlink() or metadata_path.is_symlink()
                or metadata_path.stat().st_size > 64 * 1024 or tensors_path.stat().st_size > 64 * 1024 * 1024):
            raise ValueError('Qwen 缓存路径或大小无效。')
        metadata = json.loads(metadata_path.read_text(encoding='utf-8'))
        expected_ref_text = '' if x_vector_only else job['referenceText']
        if (metadata.get('format') != 'subcue-qwen-prompt-v1' or metadata.get('key') != key
                or metadata.get('modelVersion') != session['checked']['modelVersion']
                or metadata.get('referenceSha256') != job['referenceSha256']
                or metadata.get('referenceText') != expected_ref_text
                or metadata.get('xVectorOnlyMode') is not x_vector_only
                or metadata.get('iclMode') is not (not x_vector_only)
                or metadata.get('tensorSha256') != digest(tensors_path)):
            raise ValueError('Qwen 缓存身份或完整性不匹配。')
        from safetensors.numpy import load_file
        import numpy as np
        arrays = load_file(str(tensors_path))
        expected_keys = {'ref_spk_embedding'} if x_vector_only else {'ref_code', 'ref_spk_embedding'}
        if set(arrays) != expected_keys:
            raise ValueError('Qwen 缓存字段不匹配。')
        for array in arrays.values():
            if not array.size or not np.isfinite(array).all():
                raise ValueError('Qwen 缓存张量无效。')
        if (not x_vector_only and arrays['ref_code'].ndim not in (1, 2)) or arrays['ref_spk_embedding'].ndim != 1:
            raise ValueError('Qwen 缓存张量形状无效。')
        import torch
        prompt_type = session.get('promptType')
        if prompt_type is None:
            from qwen_tts.inference.qwen3_tts_model import VoiceClonePromptItem
            prompt_type = VoiceClonePromptItem
            session['promptType'] = prompt_type
        device = session['model'].model.device
        item = prompt_type(
            ref_code=None if x_vector_only else torch.from_numpy(arrays['ref_code'].copy()).to(device),
            ref_spk_embedding=torch.from_numpy(arrays['ref_spk_embedding'].copy()).to(device),
            x_vector_only_mode=x_vector_only,
            icl_mode=not x_vector_only,
            ref_text=None if x_vector_only else job['referenceText'],
        )
        metadata_path.touch()
        tensors_path.touch()
        return [item]
    except Exception:
        metadata_path.unlink(missing_ok=True)
        tensors_path.unlink(missing_ok=True)
        return None


def load_qwen(model_directory, cache_directory):
    checked = preflight(model_directory)
    cache = Path(cache_directory)
    if not cache.is_absolute() or not cache.is_dir():
        raise ValueError('长驻缓存目录必须由主程序预先创建。')
    disk_cache = cache / 'prompt-cache-v1'
    disk_cache.mkdir(exist_ok=True)
    cache = cache / '.worker-cache'
    cache.mkdir(exist_ok=True)
    os.environ['NUMBA_CACHE_DIR'] = str(cache)
    os.environ['HF_HOME'] = str(cache / 'hf')
    os.environ['CUDA_CACHE_PATH'] = str(cache / 'cuda')
    with contextlib.redirect_stdout(sys.stderr):
        import torch
        from qwen_tts import Qwen3TTSModel
        if not torch.cuda.is_available():
            raise RuntimeError('CUDA 不可用，不自动切换引擎。')
        model = Qwen3TTSModel.from_pretrained(model_directory, device_map='cuda:0',
            dtype=torch.bfloat16 if torch.cuda.is_bf16_supported() else torch.float16,
            attn_implementation='sdpa', local_files_only=True)
        model.model.speech_tokenizer.model.float()
        torch.cuda.reset_peak_memory_stats()
    checked['weightsLoaded'] = True
    return {'model': model, 'checked': checked, 'prompts': {}, 'id': uuid.uuid4().hex,
            'healthy': True, 'cacheHits': 0, 'cacheMisses': 0, 'loadCount': 1,
            'diskCache': disk_cache, 'promptType': None,
            'memoryCacheHits': 0, 'diskCacheHits': 0}


def release_qwen(session):
    if not session:
        return
    session['prompts'].clear()
    session['model'] = None
    session['promptType'] = None
    session['healthy'] = False
    gc.collect()
    torch = sys.modules.get('torch')
    if torch is not None and torch.cuda.is_available():
        torch.cuda.empty_cache()


def batch(request, session=None):
    if request.get('provider') in ('index-local', 'gpt-local'):
        from tts_external_engines import batch as external_batch
        external_batch(request)
        return
    mock = request.get('provider') == 'mock'
    if not mock and request.get('provider') != 'qwen-local':
        raise ValueError('不支持的本地 Provider。')
    validate_jobs(request.get('jobs'), mock, languages=('Chinese',) if mock else ('Chinese', 'English', 'Japanese'))
    root = Path(request['outputDirectory'])
    if not root.is_absolute() or not root.is_dir():
        raise ValueError('输出目录必须由主程序预先创建。')
    model = None
    prompts = {}
    owns_session = False
    try:
        if not mock:
            if session is None:
                session = load_qwen(request['modelDirectory'], root)
                owns_session = True
            if not session.get('healthy'):
                raise RuntimeError('Qwen 会话已失效，请重新启动。')
            checked = session['checked']
            model = session['model']
            prompts = session['prompts']
            if any(job.get('modelVersion') != checked['modelVersion'] for job in request['jobs']):
                raise ValueError('模型或运行环境版本已变化，请重新预检并确认生成输入。')
            with contextlib.redirect_stdout(sys.stderr):
                import torch
                import numpy as np
                import soundfile as sf
        for job in request['jobs']:
            started = time.monotonic()
            emit({'type': 'job_started', 'jobId': job['jobId'], 'inputHash': job['inputHash'], 'mock': mock})
            try:
                if mock:
                    simulation = job.get('simulate', '')
                    if simulation == 'crash':
                        os._exit(18)
                    if simulation == 'oom':
                        raise RuntimeError('Mock CUDA out of memory')
                    if simulation == 'delay':
                        time.sleep(30)
                    writer = lambda path: mock_audio(path, simulation)
                else:
                    with contextlib.redirect_stdout(sys.stderr):
                        x_vector_only = is_cross_language(job)
                        key = prompt_cache_key(job, checked['modelVersion'])
                        memory_hit = key in prompts
                        cache_hit = memory_hit
                        if memory_hit:
                            session['memoryCacheHits'] += 1
                            cache_source = 'memory'
                        elif len(prompts) >= 4:
                            del prompts[next(iter(prompts))]
                        if not cache_hit:
                            cached = load_cached_prompt(session, job)
                            if cached is not None:
                                prompts[key] = cached
                                cache_hit = True
                                cache_source = 'disk'
                                session['diskCacheHits'] += 1
                        if cache_hit:
                            session['cacheHits'] += 1
                        else:
                            session['cacheMisses'] += 1
                            cache_source = 'computed'
                            reference, reference_rate = sf.read(job['referencePath'], dtype='float32')
                            if reference.ndim != 1 or not np.isfinite(reference).all():
                                raise ValueError('项目参考必须为可解码的有限单声道音频。')
                            prompts[key] = model.create_voice_clone_prompt(
                                ref_audio=(reference, reference_rate),
                                ref_text=None if x_vector_only else job['referenceText'],
                                x_vector_only_mode=x_vector_only,
                            )
                            session['promptType'] = type(prompts[key][0])
                            save_cached_prompt(session, key, job, prompts[key])
                            del reference
                        if 'seed' in job.get('parameters', {}):
                            torch.manual_seed(job['parameters']['seed'])
                        # 中文采用整轨试听通过的主声码参数，其它语言沿用原模型设置。
                        audio, rate = model.generate_voice_clone(text=job['spokenText'], language=job['language'], voice_clone_prompt=prompts[key],
                            non_streaming_mode=checked['inferenceProfile']['nonStreamingMode'],
                            **({'do_sample': checked['inferenceProfile']['chineseTalkerDoSample'],
                                'repetition_penalty': checked['inferenceProfile']['chineseRepetitionPenalty']} if job['language'] == 'Chinese' else {}))
                    samples = audio[0]
                    if samples.ndim != 1 or not samples.size or not np.isfinite(samples).all():
                        raise RuntimeError('生成结果为空、非单声道或包含非有限值。')
                    def writer(path):
                        sf.write(path, samples, rate, format='WAV', subtype='FLOAT')
                        return {'sampleRate': int(rate), 'channels': 1, 'sampleCount': int(samples.size)}
                path, specification = publish(root, job, writer)
                emit({'type': 'result', 'jobId': job['jobId'], 'inputHash': job['inputHash'], 'audioPath': str(path),
                      **specification, 'mock': mock, 'elapsedMs': int((time.monotonic() - started) * 1000),
                      'diagnostics': {} if mock else {'modelVersion': checked['modelVersion'], 'packages': checked['packages'],
                          'language': job['language'], 'referenceLanguage': job.get('referenceLanguage', 'Chinese'),
                          'cloneMode': 'x_vector_only' if x_vector_only else 'icl',
                          'device': torch.cuda.get_device_name(0), 'dtype': str(model.model.dtype),
                          'tokenizerDtype': str(model.model.speech_tokenizer.model.dtype), 'inferenceProfile': checked['inferenceProfile'],
                          'attention': 'sdpa', 'peakAllocatedBytes': torch.cuda.max_memory_allocated(),
                          'peakReservedBytes': torch.cuda.max_memory_reserved(), 'cloneConditionsCached': len(prompts),
                          'runtimeSessionId': session['id'], 'runtimeLoadCount': session['loadCount'],
                          'promptCacheHit': cache_hit, 'promptCacheHits': session['cacheHits'],
                          'promptCacheMisses': session['cacheMisses'], 'promptCacheSource': cache_source,
                          'promptMemoryCacheHits': session['memoryCacheHits'], 'promptDiskCacheHits': session['diskCacheHits'],
                          'promptCacheKey': key},
                      'usage': {'state': 'unknown'}})
            except Exception as error:
                emit({'type': 'error', 'jobId': job['jobId'], 'mock': mock,
                      'code': 'oom' if 'out of memory' in str(error).lower() else 'generation_failed', 'message': str(error), 'traceback': traceback.format_exc()})
                if not mock:
                    session['healthy'] = False
                    # 真实引擎异常后停止批次，不继续使用可能损坏或显存不足的模型。
                    break
            finally:
                if not mock:
                    writer = audio = samples = reference = None
    finally:
        if owns_session:
            prompts.clear()
            model = None
            release_qwen(session)
        elif session is None:
            model = None
            gc.collect()
            torch = sys.modules.get('torch')
            if torch is not None and torch.cuda.is_available():
                torch.cuda.empty_cache()
        model = None
    emit({'type': 'batch_finished', 'mock': mock})


def persistent(request):
    if request.get('provider') != 'qwen-local':
        raise ValueError('长驻模式第一轮仅支持 Qwen Base。')
    session = load_qwen(request['modelDirectory'], request['outputDirectory'])
    emit({'type': 'open', **session['checked'], 'runtimeSessionId': session['id'],
          'runtimeLoadCount': session['loadCount']})
    while True:
        line = sys.stdin.buffer.readline(2 * 1024 * 1024 + 1)
        if not line:
            release_qwen(session)
            return 0
        if len(line) > 2 * 1024 * 1024:
            raise ValueError('批次请求超过 2MiB。')
        current = json.loads(line)
        action = current.get('action')
        if action == 'batch':
            batch(current, session)
            if not session.get('healthy'):
                return 1
        elif action == 'unload':
            release_qwen(session)
            session = None
            emit({'type': 'unloaded'})
        elif action == 'shutdown':
            release_qwen(session)
            return 0
        else:
            raise ValueError('长驻 Worker 仅接受 batch/unload/shutdown。')


def main():
    try:
        line = sys.stdin.buffer.readline(2 * 1024 * 1024 + 1)
        if len(line) > 2 * 1024 * 1024:
            raise ValueError('批次请求超过 2MiB。')
        request = json.loads(line)
        if request.get('action') == 'open':
            return persistent(request)
        if request.get('action') == 'check':
            external = request.get('provider') in ('index-local', 'gpt-local')
            if external:
                from tts_external_engines import check
                checked = check(request['provider'], request['modelDirectory'])
            else:
                checked = preflight(request['modelDirectory'])
            cache = Path(request['outputDirectory'])
            if not cache.is_absolute() or not cache.is_dir():
                raise ValueError('预检缓存目录必须由主程序创建。')
            os.environ['NUMBA_CACHE_DIR'] = str(cache)
            os.environ['HF_HOME'] = str(cache / 'hf')
            os.environ['CUDA_CACHE_PATH'] = str(cache / 'cuda')
            with contextlib.redirect_stdout(sys.stderr):
                import torch
                import soundfile
                import librosa
                if not external:
                    from qwen_tts import Qwen3TTSModel
                if not torch.cuda.is_available():
                    raise RuntimeError('CUDA 不可用，请检查独立环境与显卡驱动。')
            emit({'type': 'check', **checked, 'device': torch.cuda.get_device_name(0),
                  'deviceBytes': torch.cuda.get_device_properties(0).total_memory, 'cuda': torch.version.cuda})
        elif request.get('action') == 'batch':
            batch(request)
        else:
            raise ValueError('未知 Worker 操作。')
    except Exception as error:
        emit({'type': 'fatal', 'message': str(error), 'code': 'preflight_or_protocol_failed', 'traceback': traceback.format_exc()})
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
